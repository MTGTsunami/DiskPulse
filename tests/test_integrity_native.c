#include "integrity.h"
#include "utils.h"
#include "test.h"
#include <string.h>

enum native_case { N_GOOD,N_DIRECTORY,N_TARGET,N_COLLISION,N_INFO,N_LINKS,N_REPARSE,N_SPARSE,N_DUPLICATE,N_REOPEN,N_NEW_ID,N_NEW_LENGTH,N_WRITE_PARTIAL,N_FLUSH,N_WRITER_CLOSE,N_READER_CLOSE,N_GUARD_CLOSE,N_ALIGNMENT };
static struct { enum native_case mode; bool unsafe,writer,guard,reader,created; unsigned int creates,duplicates,reopens,writes,reads,closes,probes;
    uint64_t length,offset; unsigned char data[8192]; } nf;
static bool fake_pin(dp_io_session *s,const dp_config *c,char *error,size_t capacity)
{
    (void)error; (void)capacity;
    if (c->drive!=L'F' || !dp_directory_syntax(c->directory,L'F')) { nf.unsafe=true; return false; }
    if (nf.mode==N_DIRECTORY) { return false; }
    (void)swprintf(s->volume,64,L"\\\\?\\Volume{12345678-1234-1234-1234-123456789abc}\\");
    (void)swprintf(s->directory,512,L"%lsowned",s->volume); s->requested_drive=L'F'; s->volume_serial=7; return true;
}
static bool fake_target(wchar_t drive,const wchar_t *volume,dp_physical_disk *disk,uint64_t *capacity,uint32_t *error,uint32_t *cleanup_error)
{
    (void)volume; *cleanup_error=0;
    if (drive!=L'F') { nf.unsafe=true; }
    if (nf.mode==N_TARGET) { *error=ERROR_NOT_SUPPORTED; return false; }
    memset(disk,0,sizeof(*disk)); disk->number=1; disk->metadata_available=true; *capacity=DP_GIB; *error=0;
    (void)snprintf(disk->model,256,"Synthetic NVMe"); (void)snprintf(disk->firmware,64,"FW1"); (void)snprintf(disk->bus,32,"NVMe"); return true;
}
static bool fake_space(dp_io_session *s,uint64_t remaining,char *e,size_t n) { (void)s;(void)remaining;(void)e;(void)n; return true; }
static BOOL fake_geometry(LPCWSTR volume,LPDWORD sectors,LPDWORD bytes,LPDWORD free_clusters,LPDWORD clusters)
{ (void)volume; *sectors=8; *bytes=512; *free_clusters=*clusters=1000; return TRUE; }
static HANDLE fake_create(LPCWSTR path,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES security,DWORD disposition,DWORD flags,HANDLE template_file)
{
    (void)security;(void)template_file; ++nf.creates;
    DWORD required=FILE_FLAG_NO_BUFFERING|FILE_FLAG_DELETE_ON_CLOSE|FILE_FLAG_OPEN_REPARSE_POINT;
    if (wcsncmp(path,L"\\\\?\\Volume{",11)!=0 || wcsstr(path,L"DiskPulse-verify-")==NULL || access!=(GENERIC_READ|GENERIC_WRITE|DELETE) ||
        share!=FILE_SHARE_READ || disposition!=CREATE_NEW || (flags&~FILE_FLAG_WRITE_THROUGH)!=required) { nf.unsafe=true; }
    if (nf.mode==N_COLLISION) { SetLastError(ERROR_FILE_EXISTS); return INVALID_HANDLE_VALUE; }
    nf.writer=nf.created=true; return (HANDLE)(uintptr_t)11;
}
static BOOL fake_info_ex(HANDLE handle,FILE_INFO_BY_HANDLE_CLASS kind,LPVOID buffer,DWORD size)
{
    FILE_ID_INFO id={0};
    if (kind!=FileIdInfo || size!=sizeof(id) || (handle!=(HANDLE)(uintptr_t)11 && handle!=(HANDLE)(uintptr_t)12 && handle!=(HANDLE)(uintptr_t)13)) { nf.unsafe=true; return FALSE; }
    if (nf.mode==N_INFO) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    id.VolumeSerialNumber=7; id.FileId.Identifier[0]=(handle==(HANDLE)(uintptr_t)13 && nf.mode==N_NEW_ID) ? 99 : 42;
    memcpy(buffer,&id,sizeof(id)); return TRUE;
}
static BOOL fake_info(HANDLE handle,LPBY_HANDLE_FILE_INFORMATION info)
{
    (void)handle; memset(info,0,sizeof(*info)); info->nNumberOfLinks=nf.mode==N_LINKS ? 2 : 1;
    info->dwFileAttributes=nf.mode==N_REPARSE ? FILE_ATTRIBUTE_REPARSE_POINT : nf.mode==N_SPARSE ? FILE_ATTRIBUTE_SPARSE_FILE : FILE_ATTRIBUTE_NORMAL; return TRUE;
}
static DWORD fake_type(HANDLE handle) { (void)handle; return FILE_TYPE_DISK; }
static BOOL fake_size(HANDLE handle,PLARGE_INTEGER size)
{ size->QuadPart=(LONGLONG)(nf.length+((handle==(HANDLE)(uintptr_t)13 && nf.mode==N_NEW_LENGTH) ? 512U : 0U)); return TRUE; }
static bool fake_verify_target(dp_io_session *s,char *e,size_t n)
{ (void)e;(void)n; (void)swprintf(s->absolute_path,640,L"F:\\owned\\synthetic.tmp"); return true; }
static bool fake_alignment(HANDLE handle,uint32_t *logical,uint32_t *physical,uint32_t *mask)
{ (void)handle; *logical=512; *physical=nf.mode==N_ALIGNMENT ? 32768 : 512; *mask=4095; return true; }
static BOOL fake_duplicate(HANDLE source_process,HANDLE source,HANDLE target_process,LPHANDLE target,DWORD access,BOOL inherit,DWORD options)
{
    (void)source_process;(void)target_process; ++nf.duplicates;
    if (source!=(HANDLE)(uintptr_t)11 || access!=GENERIC_READ || inherit || options!=0 || !nf.writer) { nf.unsafe=true; }
    if (nf.mode==N_DUPLICATE) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    nf.guard=true; *target=(HANDLE)(uintptr_t)12; return TRUE;
}
static HANDLE fake_reopen(HANDLE original,DWORD access,DWORD share,DWORD flags)
{
    ++nf.reopens;
    if (original!=(HANDLE)(uintptr_t)12 || access!=GENERIC_READ || share!=(FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE) ||
        flags!=(FILE_FLAG_NO_BUFFERING|FILE_FLAG_OPEN_REPARSE_POINT) || nf.writer || !nf.guard) { nf.unsafe=true; }
    if (nf.mode==N_REOPEN) { SetLastError(ERROR_ACCESS_DENIED); return INVALID_HANDLE_VALUE; }
    nf.reader=true; return (HANDLE)(uintptr_t)13;
}
static BOOL fake_seek(HANDLE handle,LARGE_INTEGER offset,PLARGE_INTEGER output,DWORD method)
{ (void)handle;(void)output; if (method!=FILE_BEGIN || offset.QuadPart<0 || offset.QuadPart>8192) { nf.unsafe=true; return FALSE; } nf.offset=(uint64_t)offset.QuadPart; return TRUE; }
static BOOL fake_write(HANDLE handle,LPCVOID data,DWORD count,LPDWORD bytes,LPOVERLAPPED overlapped)
{
    ++nf.writes;
    if (handle!=(HANDLE)(uintptr_t)11 || !nf.writer || !nf.created || overlapped!=NULL || count>8192-nf.offset) { nf.unsafe=true; return FALSE; }
    *bytes=nf.mode==N_WRITE_PARTIAL ? count/2 : count; memcpy(nf.data+(size_t)nf.offset,data,*bytes); nf.length=nf.offset+*bytes; return TRUE;
}
static BOOL fake_read(HANDLE handle,LPVOID data,DWORD count,LPDWORD bytes,LPOVERLAPPED overlapped)
{
    ++nf.reads;
    if (handle!=(HANDLE)(uintptr_t)13 || nf.writer || !nf.reader || !nf.guard || overlapped!=NULL || count>8192-nf.offset) { nf.unsafe=true; return FALSE; }
    *bytes=count; memcpy(data,nf.data+(size_t)nf.offset,count); return TRUE;
}
static BOOL fake_flush(HANDLE handle)
{ if (handle!=(HANDLE)(uintptr_t)11 || !nf.writer) { nf.unsafe=true; } if (nf.mode==N_FLUSH) { SetLastError(ERROR_WRITE_FAULT); return FALSE; } return TRUE; }
static BOOL fake_close(HANDLE handle)
{
    ++nf.closes; bool failed=false;
    if (handle==(HANDLE)(uintptr_t)11) { nf.writer=false; failed=nf.mode==N_WRITER_CLOSE; }
    else if (handle==(HANDLE)(uintptr_t)12) { nf.guard=false; failed=nf.mode==N_GUARD_CLOSE; }
    else if (handle==(HANDLE)(uintptr_t)13) { nf.reader=false; failed=nf.mode==N_READER_CLOSE; }
    else { nf.unsafe=true; }
    if (failed) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; } return TRUE;
}
static bool fake_probe(const wchar_t *path,DWORD *error)
{ (void)path; ++nf.probes; *error=ERROR_FILE_NOT_FOUND; return !nf.writer && !nf.guard && !nf.reader; }
static bool fake_io_close(dp_io_session *s,char *e,size_t n) { (void)e;(void)n; s->directory_count=0; return true; }
#define dp_io_pin_directory fake_pin
#define dp_verify_nvme_volume fake_target
#define dp_io_check_space fake_space
#define GetDiskFreeSpaceW fake_geometry
#define CreateFileW fake_create
#define GetFileInformationByHandleEx fake_info_ex
#define GetFileInformationByHandle fake_info
#define GetFileType fake_type
#define GetFileSizeEx fake_size
#define dp_io_verify_target fake_verify_target
#define dp_file_alignment fake_alignment
#define DuplicateHandle fake_duplicate
#define ReOpenFile fake_reopen
#define SetFilePointerEx fake_seek
#define WriteFile fake_write
#define ReadFile fake_read
#define FlushFileBuffers fake_flush
#define CloseHandle fake_close
#define dp_cleanup_probe fake_probe
#define dp_io_close fake_io_close
#include "../src/integrity_file.c"

int main(void)
{
    dp_verify_options o={.drive=L'F',.size=8192,.max_write=8192,.block_size=4096,.passes=1,.confirmed=true,.no_health=true};
    dp_cancel cancel={0}; dp_verify_backend b; dp_verify_report *r=calloc(1,sizeof(*r)); CHECK(r!=NULL);
    for (unsigned int scenario=N_GOOD; scenario<=N_ALIGNMENT; ++scenario) {
        memset(&nf,0,sizeof(nf)); nf.mode=(enum native_case)scenario;
        CHECK(dp_verify_native_backend(&b,&cancel)); b.progress=NULL;
        dp_verify_execute(&o,&b,r); dp_verify_native_destroy(&b);
        CHECK(!nf.unsafe && !nf.writer && !nf.reader && !nf.guard);
        if (scenario==N_GOOD) { CHECK(r->exit_code==0 && nf.creates==1 && nf.duplicates==1 && nf.reopens==1 && nf.writes==2 && nf.reads==2 && nf.closes==3); }
        else { CHECK(r->exit_code!=0); }
        if (scenario==N_DIRECTORY || scenario==N_TARGET) { CHECK(nf.creates==0 && nf.writes==0 && nf.probes==0); }
        if (scenario==N_COLLISION) { CHECK(nf.creates==64 && nf.writes==0 && nf.closes==0 && nf.probes==0); }
        if (scenario==N_INFO || scenario==N_LINKS || scenario==N_REPARSE || scenario==N_SPARSE || scenario==N_DUPLICATE || scenario==N_ALIGNMENT) { CHECK(nf.writes==0 && nf.reads==0); }
        if (scenario==N_REOPEN || scenario==N_NEW_ID || scenario==N_NEW_LENGTH || scenario==N_WRITER_CLOSE) { CHECK(nf.reads==0); }
        if (scenario==N_WRITE_PARTIAL) { CHECK(nf.writes==1 && nf.reads==0 && r->writes.reserved==4096 && r->writes.transferred==2048); }
        if (scenario==N_WRITER_CLOSE || scenario==N_READER_CLOSE || scenario==N_GUARD_CLOSE) { CHECK(!r->cleanup_verified && r->outcome==DP_VERIFY_CLEANUP); }
    }
    memset(&nf,0,sizeof(nf)); CHECK(dp_verify_native_backend(&b,&cancel)); b.progress=NULL;
    dp_verify_ledger ledger={.limit=8192,.planned=8192}; dp_verify_target target; wchar_t path[640]; dp_verify_fault f={0};
    CHECK(b.open(b.context,&o,&ledger,1,&target,path,640,&f));
    void *buffer=VirtualAlloc(NULL,8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE); CHECK(buffer!=NULL);
    dp_verify_transfer transfer=b.transfer(b.context,true,0,buffer,4096);
    CHECK(!transfer.issued && transfer.fault.outcome==DP_VERIFY_BUDGET && nf.writes==0);
    CHECK(dp_verify_reserve(&ledger,4096)); transfer=b.transfer(b.context,true,0,buffer,4096); CHECK(transfer.issued && transfer.success);
    transfer=b.transfer(b.context,true,4096,buffer,4096); CHECK(!transfer.issued && nf.writes==1); /* No reused reservation. */
    CHECK(b.close(b.context,&f)); dp_verify_native_destroy(&b); CHECK(VirtualFree(buffer,0,MEM_RELEASE));
    memset(&nf,0,sizeof(nf)); nf.mode=N_DUPLICATE; ledger.reserved=0;
    CHECK(dp_verify_native_backend(&b,&cancel));
    CHECK(!b.open(b.context,&o,&ledger,1,&target,path,640,&f));
    CHECK(dp_verify_reserve(&ledger,4096));
    buffer=VirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE); CHECK(buffer!=NULL);
    transfer=b.transfer(b.context,true,0,buffer,4096);
    CHECK(!transfer.issued && nf.writes==0 && !nf.unsafe);
    CHECK(b.close(b.context,&f)); dp_verify_native_destroy(&b); CHECK(VirtualFree(buffer,0,MEM_RELEASE));
    free(r); (void)puts("VERIFY_NATIVE_DATA_WRITES=0 (all filesystem data calls substituted)"); return EXIT_SUCCESS;
}
