#include "integrity.h"
#include "utils.h"
#include <stdlib.h>
#include <string.h>

typedef struct verify_file {
    dp_io_session owner;
    HANDLE guard;
    FILE_ID_INFO identity;
    dp_verify_options options;
    dp_verify_target target;
    dp_verify_ledger *ledger;
    dp_cancel *cancel;
    uint64_t next_write, claimed_reservation;
    bool identity_set, reading, flushed, poisoned, close_attempted, close_ok, ready;
    uint32_t cleanup_error;
    bool announced;
} verify_file;

static bool fault(dp_verify_fault *f, dp_verify_outcome outcome, DWORD error)
{ f->outcome=outcome; f->windows_error=error; return false; }
static bool same_identity(const FILE_ID_INFO *a, const FILE_ID_INFO *b)
{ return a->VolumeSerialNumber==b->VolumeSerialNumber && memcmp(&a->FileId,&b->FileId,sizeof(a->FileId))==0; }
static bool check_handle(verify_file *v, HANDLE handle, uint64_t expected_length, dp_verify_fault *f)
{
    FILE_ID_INFO identity; BY_HANDLE_FILE_INFORMATION info; LARGE_INTEGER length;
    char message[256]; HANDLE saved=v->owner.file; bool volume_ok;
    if (handle==NULL || handle==INVALID_HANDLE_VALUE || !v->identity_set ||
        !GetFileInformationByHandleEx(handle,FileIdInfo,&identity,sizeof(identity)) ||
        !GetFileInformationByHandle(handle,&info)) { return fault(f,DP_VERIFY_IDENTITY,GetLastError()); }
    if (!same_identity(&v->identity,&identity) || info.nNumberOfLinks!=1 || GetFileType(handle)!=FILE_TYPE_DISK ||
        (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_COMPRESSED|FILE_ATTRIBUTE_ENCRYPTED|FILE_ATTRIBUTE_SPARSE_FILE))!=0) {
        return fault(f,DP_VERIFY_IDENTITY,ERROR_FILE_INVALID);
    }
    v->owner.file=handle; volume_ok=dp_io_verify_target(&v->owner,message,sizeof(message)); v->owner.file=saved;
    if (!volume_ok) { return fault(f,DP_VERIFY_IDENTITY,ERROR_NOT_SAME_DEVICE); }
    if (!GetFileSizeEx(handle,&length)) { return fault(f,DP_VERIFY_LENGTH,GetLastError()); }
    if (length.QuadPart<0 || (uint64_t)length.QuadPart!=expected_length) { return fault(f,DP_VERIFY_LENGTH,ERROR_FILE_INVALID); }
    return true;
}
static bool check_target(verify_file *v, dp_verify_fault *f)
{
    dp_physical_disk disk; uint64_t capacity; uint32_t error,cleanup_error;
    if (!dp_verify_nvme_volume(v->options.drive,v->owner.volume,&disk,&capacity,&error,&cleanup_error)) {
        if (cleanup_error) { v->cleanup_error=cleanup_error; }
        return fault(f,cleanup_error ? DP_VERIFY_CLEANUP : DP_VERIFY_IDENTITY,error);
    }
    if (capacity!=v->target.capacity || disk.number!=v->target.disk.number || strcmp(disk.model,v->target.disk.model)!=0 ||
        strcmp(disk.firmware,v->target.disk.firmware)!=0) { return fault(f,DP_VERIFY_IDENTITY,ERROR_MEDIA_CHANGED); }
    return true;
}
static bool file_validate(void *opaque, uint64_t length, dp_verify_fault *f)
{
    verify_file *v=opaque;
    return check_handle(v,v->owner.file,length,f) && check_target(v,f);
}
static bool file_close(void *opaque, dp_verify_fault *f)
{
    verify_file *v=opaque; bool ok=v->cleanup_error==0; DWORD code=v->cleanup_error; char message[256];
    if (v->close_attempted) { return v->close_ok ? true : fault(f,DP_VERIFY_CLEANUP,ERROR_INVALID_HANDLE); }
    v->close_attempted=true;
    v->ready=false;
    /* Close only acquired handles. DELETE_ON_CLOSE stays with the original
     * CREATE_NEW object retained by guard, never a later pathname lookup. */
    if (v->owner.file!=NULL && v->owner.file!=INVALID_HANDLE_VALUE) {
        if (!CloseHandle(v->owner.file)) { ok=false; code=GetLastError(); }
        v->owner.file=INVALID_HANDLE_VALUE;
    }
    if (v->guard!=NULL) { if (!CloseHandle(v->guard)) { ok=false; code=GetLastError(); } v->guard=NULL; }
    if (v->owner.created) {
        bool removed=false;
        for (unsigned int attempt=0; attempt<100; ++attempt) {
            DWORD probe;
            if (dp_cleanup_probe(v->owner.path,&probe)) { removed=true; break; }
            if (code==0) { code=probe; }
            if (probe!=ERROR_ACCESS_DENIED && probe!=ERROR_FILE_EXISTS) { break; }
            Sleep(10);
        }
        if (!removed) { ok=false; }
    }
    /* The shared cleanup releases ancestor pins only after the exact-path probe. */
    if (!dp_io_close(&v->owner,message,sizeof(message))) { ok=false; if (code==0) { code=ERROR_INVALID_HANDLE; } }
    v->close_ok=ok;
    return ok ? true : fault(f,DP_VERIFY_CLEANUP,code ? code : ERROR_FILE_INVALID);
}
static bool file_open(void *opaque, const dp_verify_options *o, dp_verify_ledger *ledger, uint32_t pass,
                      dp_verify_target *target, wchar_t *path, size_t path_capacity, dp_verify_fault *f)
{
    verify_file *v=opaque; dp_config config={0}; char message[256];
    uint64_t planned; DWORD sectors,bytes,free_clusters,clusters; uint32_t error,logical,physical,mask;
    static volatile LONG sequence; LARGE_INTEGER now;
    if (path_capacity) { path[0]=0; }
    if (!v->close_attempted || !v->close_ok || !dp_verify_plan(o,&planned) || !o->confirmed || ledger==NULL ||
        ledger->limit!=o->max_write || ledger->planned!=planned || ledger->reserved!=v->claimed_reservation || pass==0 || pass>o->passes) {
        return fault(f,DP_VERIFY_SETUP,ERROR_INVALID_PARAMETER);
    }
    memset(&v->owner,0,sizeof(v->owner)); v->owner.file=INVALID_HANDLE_VALUE;
    v->guard=NULL; v->close_attempted=false; v->close_ok=false; v->identity_set=false;
    v->reading=v->flushed=v->poisoned=false; v->next_write=0; v->options=*o; v->ledger=ledger;
    v->ready=false;
    v->cleanup_error=0;
    v->announced=false;
    v->owner.file_size=o->size; v->owner.block_size=o->block_size;
    if (dp_cancelled(v->cancel)) { return fault(f,DP_VERIFY_CANCELLED,ERROR_OPERATION_ABORTED); }
    config.drive=o->drive;
    if (o->directory[0]) { (void)swprintf(config.directory,260,L"%ls",o->directory); }
    else { (void)swprintf(config.directory,260,L"%lc:\\",o->drive); } /* Explicit selected-volume root, never another-drive fallback. */
    if (!dp_io_pin_directory(&v->owner,&config,message,sizeof(message))) { return fault(f,DP_VERIFY_SETUP,ERROR_BAD_PATHNAME); }
    if (!dp_verify_nvme_volume(o->drive,v->owner.volume,&v->target.disk,&v->target.capacity,&error,&v->cleanup_error)) {
        return fault(f,v->cleanup_error ? DP_VERIFY_CLEANUP : (error==ERROR_NOT_SUPPORTED || error==ERROR_INVALID_FUNCTION ? DP_VERIFY_UNSUPPORTED : DP_VERIFY_SETUP),error);
    }
    (void)swprintf(v->target.volume,64,L"%ls",v->owner.volume);
    if (o->size>v->target.capacity || !GetDiskFreeSpaceW(v->owner.volume,&sectors,&bytes,&free_clusters,&clusters) ||
        !dp_u64_multiply(sectors,bytes,&v->owner.cluster_size) || v->owner.cluster_size==0 ||
        !dp_io_check_space(&v->owner,o->size,message,sizeof(message))) { return fault(f,DP_VERIFY_SETUP,ERROR_DISK_FULL); }
    if (!QueryPerformanceCounter(&now)) { return fault(f,DP_VERIFY_SETUP,ERROR_NOT_SUPPORTED); }
    for (unsigned int attempt=0; attempt<64; ++attempt) {
        if (dp_cancelled(v->cancel)) { return fault(f,DP_VERIFY_CANCELLED,ERROR_OPERATION_ABORTED); }
        DWORD flags=FILE_FLAG_NO_BUFFERING|FILE_FLAG_DELETE_ON_CLOSE|FILE_FLAG_OPEN_REPARSE_POINT;
        if (o->write_through) { flags|=FILE_FLAG_WRITE_THROUGH; }
        const wchar_t *separator=v->owner.directory[wcslen(v->owner.directory)-1]==L'\\' ? L"" : L"\\";
        int count=swprintf(v->owner.path,640,L"%ls%lsDiskPulse-verify-%lu-%016llx-%lu.tmp",v->owner.directory,separator,
            (unsigned long)GetCurrentProcessId(),(unsigned long long)now.QuadPart,(unsigned long)(DWORD)InterlockedIncrement(&sequence));
        if (count<0 || count>=640) { return fault(f,DP_VERIFY_SETUP,ERROR_FILENAME_EXCED_RANGE); }
        /* Deny other writes/deletes throughout the original file-object lifetime.
         * Read sharing is necessary for the later fresh read-only file object. */
        v->owner.file=CreateFileW(v->owner.path,GENERIC_READ|GENERIC_WRITE|DELETE,FILE_SHARE_READ,NULL,CREATE_NEW,flags,NULL);
        if (v->owner.file!=INVALID_HANDLE_VALUE) { v->owner.created=true; break; }
        error=GetLastError(); if (error!=ERROR_FILE_EXISTS && error!=ERROR_ALREADY_EXISTS) { return fault(f,DP_VERIFY_SETUP,error); }
    }
    if (!v->owner.created) { return fault(f,DP_VERIFY_SETUP,ERROR_FILE_EXISTS); }
    (void)swprintf(path,path_capacity,L"%ls",v->owner.path);
    if (!GetFileInformationByHandleEx(v->owner.file,FileIdInfo,&v->identity,sizeof(v->identity))) { return fault(f,DP_VERIFY_IDENTITY,GetLastError()); }
    v->identity_set=true;
    if (!check_handle(v,v->owner.file,0,f)) { return false; }
    /* Keep the report's owned path in volume-GUID form, including on cleanup
     * failure after a drive-letter reassignment. Progress may use the DOS path. */
    if (!dp_file_alignment(v->owner.file,&logical,&physical,&mask) || !dp_alignment_resolve(logical,physical,mask,&v->target.alignment) ||
        !dp_is_aligned(o->block_size,v->target.alignment.request_alignment) || !dp_is_aligned(o->size,v->target.alignment.request_alignment)) {
        return fault(f,DP_VERIFY_SETUP,ERROR_INVALID_PARAMETER);
    }
    /* Duplicate, not ReOpenFile: same original file object keeps deny-write/delete
     * sharing and delete-on-close. The guard itself has GENERIC_READ only. */
    if (!DuplicateHandle(GetCurrentProcess(),v->owner.file,GetCurrentProcess(),&v->guard,GENERIC_READ,FALSE,0)) { return fault(f,DP_VERIFY_SETUP,GetLastError()); }
    if (!check_handle(v,v->guard,0,f)) { return false; }
    v->ready=true; *target=v->target; return true;
}
static dp_verify_transfer file_transfer(void *opaque, bool write, uint64_t offset, void *buffer, uint32_t length)
{
    verify_file *v=opaque; dp_verify_transfer result={0}; LARGE_INTEGER position; DWORD bytes=0; char message[256];
    result.fault.outcome=write ? DP_VERIFY_WRITE_IO : DP_VERIFY_READ_IO;
    if (!v->ready || !v->owner.created || v->guard==NULL || v->poisoned || v->close_attempted || write==v->reading ||
        !dp_io_request_valid(&v->target.alignment,(uintptr_t)buffer,offset,length,v->options.size)) {
        result.fault.windows_error=ERROR_INVALID_PARAMETER; return result;
    }
    if (write) {
        if (v->ledger==NULL || v->claimed_reservation>v->ledger->reserved || v->ledger->reserved-v->claimed_reservation!=length ||
            v->ledger->reserved>v->ledger->limit || v->ledger->reserved>v->ledger->planned) {
            result.fault.outcome=DP_VERIFY_BUDGET; result.fault.windows_error=ERROR_DISK_FULL; return result;
        }
        v->claimed_reservation=v->ledger->reserved; /* Single-use reservation, including preflight failure. */
        if (offset!=v->next_write) { result.fault.windows_error=ERROR_INVALID_PARAMETER; return result; }
        if (!dp_io_check_space(&v->owner,v->options.size-offset,message,sizeof(message))) { result.fault.windows_error=ERROR_DISK_FULL; return result; }
    }
    if (dp_cancelled(v->cancel)) { result.fault.outcome=DP_VERIFY_CANCELLED; result.fault.windows_error=ERROR_OPERATION_ABORTED; return result; }
    if (!check_handle(v,v->owner.file,write ? v->next_write : v->options.size,&result.fault)) { v->poisoned=true; return result; }
    position.QuadPart=(LONGLONG)offset;
    if (!SetFilePointerEx(v->owner.file,position,NULL,FILE_BEGIN)) { result.fault.windows_error=GetLastError(); return result; }
    if (dp_cancelled(v->cancel)) { result.fault.outcome=DP_VERIFY_CANCELLED; result.fault.windows_error=ERROR_OPERATION_ABORTED; return result; }
    result.issued=true;
    result.success=(write ? WriteFile(v->owner.file,buffer,length,&bytes,NULL) : ReadFile(v->owner.file,buffer,length,&bytes,NULL))!=FALSE;
    result.bytes=bytes; result.fault.windows_error=result.success ? 0 : GetLastError();
    if (!result.success || bytes!=length) { v->poisoned=true; }
    else if (write) { v->next_write+=length; }
    return result;
}
static bool file_flush(void *opaque, dp_verify_fault *f)
{
    verify_file *v=opaque;
    if (!v->ready || v->reading || v->poisoned || v->next_write!=v->options.size) { return fault(f,DP_VERIFY_FLUSH,ERROR_INVALID_DATA); }
    if (!check_handle(v,v->owner.file,v->options.size,f)) { return false; }
    if (dp_cancelled(v->cancel)) { return fault(f,DP_VERIFY_CANCELLED,ERROR_OPERATION_ABORTED); }
    if (!FlushFileBuffers(v->owner.file)) { return fault(f,DP_VERIFY_FLUSH,GetLastError()); }
    v->flushed=true; return true;
}
static bool file_reopen(void *opaque, dp_verify_fault *f)
{
    verify_file *v=opaque; uint32_t logical,physical,mask; dp_alignment alignment;
    if (!v->ready || !v->flushed || v->poisoned || v->reading) { return fault(f,DP_VERIFY_REOPEN,ERROR_INVALID_DATA); }
    if (!check_handle(v,v->owner.file,v->options.size,f)) { return false; }
    v->ready=false;
    if (!CloseHandle(v->owner.file)) { v->cleanup_error=GetLastError(); v->owner.file=INVALID_HANDLE_VALUE; v->poisoned=true; return fault(f,DP_VERIFY_REOPEN,v->cleanup_error); }
    v->owner.file=INVALID_HANDLE_VALUE; v->reading=true; /* No write-capable data handle remains. */
    if (!check_handle(v,v->guard,v->options.size,f) || !check_target(v,f)) { return false; }
    if (dp_cancelled(v->cancel)) { return fault(f,DP_VERIFY_CANCELLED,ERROR_OPERATION_ABORTED); }
    /* The original file object still records write/delete access, so this new
     * object must share those rights. The original object's deny-write/delete
     * policy remains effective through the reduced-rights duplicate guard. */
    v->owner.file=ReOpenFile(v->guard,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        FILE_FLAG_NO_BUFFERING|FILE_FLAG_OPEN_REPARSE_POINT);
    if (v->owner.file==INVALID_HANDLE_VALUE) { return fault(f,DP_VERIFY_REOPEN,GetLastError()); }
    if (!check_handle(v,v->owner.file,v->options.size,f)) { return false; }
    if (!dp_file_alignment(v->owner.file,&logical,&physical,&mask) || !dp_alignment_resolve(logical,physical,mask,&alignment) ||
        alignment.request_alignment!=v->target.alignment.request_alignment || alignment.buffer_alignment!=v->target.alignment.buffer_alignment) {
        return fault(f,DP_VERIFY_REOPEN,ERROR_INVALID_DATA);
    }
    v->ready=true; return true;
}
static bool file_clock(void *opaque, uint64_t *ticks)
{ LARGE_INTEGER now; (void)opaque; if (!QueryPerformanceCounter(&now) || now.QuadPart<0) { return false; } *ticks=(uint64_t)now.QuadPart; return true; }
static bool file_cancelled(void *opaque) { return dp_cancelled(((verify_file*)opaque)->cancel); }
static bool file_progress(void *opaque, uint32_t pass, bool write, uint64_t offset, uint64_t size)
{
    verify_file *v=opaque;
    if (!v->announced) {
        if (!dp_fprint_path(stderr,"Verification temporary file: ",v->owner.absolute_path)) { return false; }
        (void)fprintf(stderr,"Creation: CREATE_NEW; delete-on-close: enabled; original object denies write/delete sharing; guard rights: GENERIC_READ.\n");
        v->announced=true;
    }
    (void)fprintf(stderr,"Verify pass %u %s: %.2f%% (%llu/%llu bytes)\n",pass,write ? "write" : "read/compare",
        size ? 100.0*(double)offset/(double)size : 0,(unsigned long long)offset,(unsigned long long)size);
    return fflush(stderr)==0 && !ferror(stderr);
}
static bool file_temperature(void *opaque, dp_health_temperature *result)
{
    verify_file *v=opaque; dp_verify_fault f={0};
    memset(result,0,sizeof(*result)); result->state=DP_HEALTH_UNAVAILABLE;
    if (!check_handle(v,v->owner.file,v->reading ? v->options.size : v->next_write,&f) || !check_target(v,&f)) {
        result->windows_error=f.windows_error; return false;
    }
    bool ok=dp_health_temperature_query(&v->target.disk,result);
    if (result->cleanup_error) { v->cleanup_error=result->cleanup_error; }
    if (!check_target(v,&f)) { result->state=DP_HEALTH_UNAVAILABLE; result->identity_verified=false; result->windows_error=f.windows_error; return false; }
    return ok;
}
static void file_health(void *opaque, dp_scan_health_sample *sample, uint32_t *cleanup_error)
{
    verify_file *v=opaque; dp_health_report *health; dp_health_options options={0}; dp_verify_fault f={0};
    memset(sample,0,sizeof(*sample)); sample->attempted=true; sample->state=DP_HEALTH_UNAVAILABLE; *cleanup_error=0;
    for (size_t i=0; i<DP_SCAN_HEALTH_FIELDS; ++i) { sample->fields[i].state=DP_HEALTH_UNAVAILABLE; (void)snprintf(sample->fields[i].name,64,"%s",dp_snapshot_field_name(i)); }
    if (!check_target(v,&f)) { sample->error=f.windows_error; *cleanup_error=v->cleanup_error; return; }
    health=calloc(1,sizeof(*health)); if (health==NULL) { sample->error=ERROR_NOT_ENOUGH_MEMORY; return; }
    options.disk=v->target.disk.number; dp_health_collect(&options,health);
    if (health->device_count==1 && health->devices[0].number_verified && health->devices[0].metadata.number==options.disk) {
        const dp_health_device *d=&health->devices[0]; sample->state=d->smart_query.state;
        sample->error=d->cleanup_error ? d->cleanup_error : d->smart_query.windows_error; sample->property=d->smart_query.property;
        sample->valid=sample->state==DP_HEALTH_AVAILABLE && sample->error==0;
        *cleanup_error=d->cleanup_error;
        if (*cleanup_error) { sample->state=DP_HEALTH_UNAVAILABLE; v->cleanup_error=*cleanup_error; }
        (void)snprintf(sample->model,256,"%s",d->metadata.model); (void)snprintf(sample->firmware,64,"%s",d->metadata.firmware);
        for (size_t i=0; i<DP_SCAN_HEALTH_FIELDS; ++i) { for (size_t j=0; j<d->field_count; ++j) {
            if (strcmp(d->fields[j].name,dp_snapshot_field_name(i))==0) { sample->fields[i]=d->fields[j]; break; }
        } }
    } else { sample->error=health->selection_error ? health->selection_error : ERROR_NOT_READY; }
    free(health);
    if (!check_target(v,&f)) { sample->valid=false; sample->state=DP_HEALTH_UNAVAILABLE; sample->error=f.windows_error; *cleanup_error=v->cleanup_error; }
}
bool dp_verify_native_backend(dp_verify_backend *b, dp_cancel *cancel)
{
    LARGE_INTEGER frequency; verify_file *v;
    memset(b,0,sizeof(*b));
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart<=0) { return false; }
    v=calloc(1,sizeof(*v)); if (v==NULL) { return false; }
    v->cancel=cancel; v->close_attempted=v->close_ok=true; v->owner.file=INVALID_HANDLE_VALUE;
    b->context=v; b->frequency=(uint64_t)frequency.QuadPart; b->open=file_open; b->transfer=file_transfer;
    b->flush=file_flush; b->reopen=file_reopen; b->validate=file_validate; b->close=file_close;
    b->clock=file_clock; b->cancelled=file_cancelled; b->temperature=file_temperature; b->health=file_health;
    b->progress=file_progress;
    return true;
}
void dp_verify_native_destroy(dp_verify_backend *b)
{
    if (b->context!=NULL) { dp_verify_fault f={0}; (void)file_close(b->context,&f); free(b->context); b->context=NULL; }
}
