#ifndef DISKPULSE_VERIFY_FIXTURE_H
#define DISKPULSE_VERIFY_FIXTURE_H
#include "integrity.h"
#include <string.h>

enum verify_scenario { VF_GOOD,VF_BIT,VF_MULTIPLE,VF_BLOCK,VF_OFFSET,VF_STALE_SECOND,VF_PARTIAL_WRITE,VF_WRITE_ERROR,
    VF_PARTIAL_READ,VF_READ_ERROR,VF_FLUSH,VF_REOPEN,VF_IDENTITY,VF_LENGTH_WRITE,VF_LENGTH_READ,VF_OPEN,VF_CLOSE,
    VF_CANCEL_WRITE,VF_CANCEL_READ,VF_HOT_WRITE,VF_HOT_READ,VF_MONITOR_WRITE,VF_MONITOR_READ,VF_RECOVER,VF_BAD_COUNT,
    VF_HEALTH_CLOSE,VF_PROGRESS,VF_ALIGNMENT };
typedef struct verify_fake {
    unsigned char data[32768]; dp_verify_options options; dp_verify_ledger *ledger;
    enum verify_scenario scenario; uint64_t ticks,length,claimed;
    unsigned int opens,closes,writes,reads,flushes,reopens,polls,snapshots;
    uint32_t pass,clocks_after_read; bool writer,reader,guard,cancel,unsafe,clock_failure_after_write,clock_failure_after_compare;
} verify_fake;
static bool vf_fault(dp_verify_fault *f,dp_verify_outcome outcome,uint32_t error) { f->outcome=outcome; f->windows_error=error; return false; }
static bool vf_open(void *opaque,const dp_verify_options *o,dp_verify_ledger *ledger,uint32_t pass,dp_verify_target *target,wchar_t *path,size_t count,dp_verify_fault *f)
{
    verify_fake *v=opaque; ++v->opens; v->options=*o; v->pass=pass; v->ledger=ledger; v->length=0;
    if (!o->confirmed || o->size>sizeof(v->data) || v->writer || v->reader || v->guard) { v->unsafe=true; return vf_fault(f,DP_VERIFY_SETUP,ERROR_INVALID_PARAMETER); }
    if (v->scenario==VF_OPEN) { return vf_fault(f,DP_VERIFY_SETUP,ERROR_ACCESS_DENIED); }
    v->writer=v->guard=true; memset(v->data,0,sizeof(v->data));
    (void)swprintf(path,count,L"F:\\DiskPulse-synthetic-pass-%u.tmp",pass);
    memset(target,0,sizeof(*target)); target->capacity=DP_MIB; target->disk.number=1; target->disk.metadata_available=true;
    (void)snprintf(target->disk.model,256,"Synthetic NVMe"); (void)snprintf(target->disk.firmware,64,"FW1"); (void)snprintf(target->disk.bus,32,"NVMe");
    (void)swprintf(target->volume,64,L"\\\\?\\Volume{12345678-1234-1234-1234-123456789abc}\\");
    target->alignment.logical_sector=target->alignment.physical_sector=512;
    target->alignment.request_alignment=v->scenario==VF_ALIGNMENT ? 3 : 512; target->alignment.buffer_alignment=4096;
    return true;
}
static dp_verify_transfer vf_transfer(void *opaque,bool write,uint64_t offset,void *buffer,uint32_t count)
{
    verify_fake *v=opaque; dp_verify_transfer r={0}; r.fault.outcome=write ? DP_VERIFY_WRITE_IO : DP_VERIFY_READ_IO;
    if ((write && !v->writer) || (!write && (!v->reader || v->writer)) || !v->guard || offset>v->options.size || count>v->options.size-offset ||
        offset%512 || count%512 || (uintptr_t)buffer%4096) { v->unsafe=true; r.fault.windows_error=ERROR_INVALID_PARAMETER; return r; }
    if (write && (v->ledger->reserved-v->claimed!=count || v->ledger->reserved>v->ledger->limit)) { v->unsafe=true; r.fault.outcome=DP_VERIFY_BUDGET; return r; }
    r.issued=true; r.success=true; r.bytes=count; v->ticks+=10;
    if (write) {
        v->claimed=v->ledger->reserved; ++v->writes;
        if (v->scenario==VF_PARTIAL_WRITE || v->scenario==VF_WRITE_ERROR) { r.bytes=count/2; }
        memcpy(v->data+(size_t)offset,buffer,r.bytes); v->length=offset+r.bytes;
        if (v->scenario==VF_WRITE_ERROR) { r.success=false; r.fault.windows_error=ERROR_WRITE_FAULT; }
        if (v->scenario==VF_CANCEL_WRITE) { v->cancel=true; }
        if (v->scenario==VF_LENGTH_WRITE && offset+count==v->options.size) { v->length-=512; }
        if (v->scenario==VF_BAD_COUNT) { r.bytes=count+1; }
    } else {
        ++v->reads;
        if (v->scenario==VF_PARTIAL_READ || v->scenario==VF_READ_ERROR) { r.bytes=count/2; }
        memcpy(buffer,v->data+(size_t)offset,r.bytes);
        if (v->scenario==VF_READ_ERROR) { r.success=false; r.fault.windows_error=ERROR_READ_FAULT; }
        if (v->scenario==VF_BIT || (v->scenario==VF_RECOVER && v->reads==1)) { ((unsigned char*)buffer)[17]^=1; }
        if (v->scenario==VF_MULTIPLE) { ((unsigned char*)buffer)[0]^=1; ((unsigned char*)buffer)[count/2]^=3; ((unsigned char*)buffer)[count-1]^=128; }
        if (v->scenario==VF_BLOCK) { for (uint32_t i=0; i<count; ++i) { ((unsigned char*)buffer)[i]^=255; } }
        if (v->scenario==VF_OFFSET) { (void)dp_verify_pattern(buffer,count,offset+512,v->options.seed,v->pass,1); }
        if (v->scenario==VF_STALE_SECOND && v->pass==2) { (void)dp_verify_pattern(buffer,count,offset,v->options.seed,1,1); }
        if (v->scenario==VF_CANCEL_READ) { v->cancel=true; }
        if (v->scenario==VF_LENGTH_READ && offset+count==v->options.size) { v->length+=512; }
    }
    return r;
}
static bool vf_validate(void *opaque,uint64_t length,dp_verify_fault *f)
{ verify_fake *v=opaque; return v->length==length ? true : vf_fault(f,DP_VERIFY_LENGTH,ERROR_FILE_INVALID); }
static bool vf_flush(void *opaque,dp_verify_fault *f)
{ verify_fake *v=opaque; ++v->flushes; v->ticks+=5; return v->scenario==VF_FLUSH ? vf_fault(f,DP_VERIFY_FLUSH,ERROR_WRITE_FAULT) : true; }
static bool vf_reopen(void *opaque,dp_verify_fault *f)
{
    verify_fake *v=opaque; ++v->reopens; v->writer=false;
    if (!v->guard || v->length!=v->options.size) { v->unsafe=true; return vf_fault(f,DP_VERIFY_REOPEN,ERROR_FILE_INVALID); }
    if (v->scenario==VF_REOPEN) { return vf_fault(f,DP_VERIFY_REOPEN,ERROR_ACCESS_DENIED); }
    if (v->scenario==VF_IDENTITY) { return vf_fault(f,DP_VERIFY_IDENTITY,ERROR_NOT_SAME_DEVICE); }
    v->reader=true; v->ticks+=2000; return true;
}
static bool vf_close(void *opaque,dp_verify_fault *f)
{ verify_fake *v=opaque; ++v->closes; v->writer=v->reader=v->guard=false; return v->scenario==VF_CLOSE ? vf_fault(f,DP_VERIFY_CLEANUP,ERROR_INVALID_HANDLE) : true; }
static bool vf_clock(void *opaque,uint64_t *ticks)
{
    verify_fake *v=opaque;
    if (v->clock_failure_after_write && v->writes) { return false; }
    if (v->reads && v->clock_failure_after_compare && ++v->clocks_after_read>=3) { return false; }
    *ticks=++v->ticks; return true;
}
static bool vf_cancel(void *opaque) { return ((verify_fake*)opaque)->cancel; }
static bool vf_temperature(void *opaque,dp_health_temperature *result)
{
    verify_fake *v=opaque; ++v->polls; memset(result,0,sizeof(*result));
    result->state=DP_HEALTH_AVAILABLE; result->identity_verified=result->value_reported=true; result->kelvin=300; result->property=49;
    if (v->scenario==VF_HOT_WRITE || (v->scenario==VF_HOT_READ && v->reader)) { result->kelvin=339; }
    if (v->scenario==VF_MONITOR_WRITE || (v->scenario==VF_MONITOR_READ && v->reader)) { result->state=DP_HEALTH_UNAVAILABLE; result->windows_error=ERROR_NOT_SUPPORTED; return false; }
    return true;
}
static void vf_health(void *opaque,dp_scan_health_sample *s,uint32_t *cleanup_error)
{
    verify_fake *v=opaque; memset(s,0,sizeof(*s)); s->attempted=s->valid=true; s->state=DP_HEALTH_AVAILABLE; s->property=49;
    (void)snprintf(s->model,256,"Synthetic NVMe"); (void)snprintf(s->firmware,64,"FW1");
    for (size_t i=0; i<DP_SCAN_HEALTH_FIELDS; ++i) {
        (void)snprintf(s->fields[i].name,64,"%s",dp_snapshot_field_name(i)); (void)snprintf(s->fields[i].raw,64,"%u",v->snapshots);
        (void)snprintf(s->fields[i].value,64,"%u",v->snapshots); s->fields[i].unit="fixture counter"; s->fields[i].state=DP_HEALTH_AVAILABLE;
    }
    (void)snprintf(s->fields[6].raw,64,v->snapshots ? "18446744073709551617" : "18446744073709551616");
    *cleanup_error=v->scenario==VF_HEALTH_CLOSE ? ERROR_INVALID_HANDLE : 0;
    if (*cleanup_error) { s->valid=false; s->state=DP_HEALTH_UNAVAILABLE; s->error=*cleanup_error; }
    ++v->snapshots;
}
static bool vf_progress(void *opaque,uint32_t pass,bool write,uint64_t offset,uint64_t size)
{ (void)pass; (void)write; (void)offset; (void)size; return ((verify_fake*)opaque)->scenario!=VF_PROGRESS; }
static void verify_fixture(dp_verify_options *o,dp_verify_backend *b,verify_fake *v)
{
    memset(o,0,sizeof(*o)); memset(b,0,sizeof(*b)); memset(v,0,sizeof(*v));
    o->drive=L'F'; o->size=o->max_write=8192; o->block_size=4096; o->passes=1; o->confirmed=o->seed_explicit=o->no_health=true;
    o->seed=12345; o->max_rereads=16; o->temperature_interval=1;
    b->context=v; b->frequency=1000; b->open=vf_open; b->transfer=vf_transfer; b->validate=vf_validate; b->flush=vf_flush; b->reopen=vf_reopen;
    b->close=vf_close; b->clock=vf_clock; b->cancelled=vf_cancel; b->temperature=vf_temperature; b->health=vf_health; b->progress=vf_progress;
}
#endif
