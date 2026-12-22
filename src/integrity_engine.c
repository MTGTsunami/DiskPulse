#include "integrity.h"
#include "utils.h"
#include <stdlib.h>
#include <string.h>

const char *dp_verify_outcome_name(dp_verify_outcome outcome)
{
    static const char *names[]={"skipped","verified","invalid_arguments","confirmation_required","budget_rejected","unsupported_target","setup_or_timing_failure",
        "write_io_failure","partial_write","flush_failure","reopen_failure","file_identity_mismatch","file_length_changed","read_io_failure","partial_read",
        "data_mismatch","cancelled","thermal_stop","monitoring_unavailable","cleanup_failure","output_failure"};
    return (unsigned int)outcome<sizeof(names)/sizeof(names[0]) ? names[outcome] : "invalid_outcome";
}
int dp_verify_exit(dp_verify_outcome outcome)
{
    switch (outcome) {
    case DP_VERIFY_OK: return 0;
    case DP_VERIFY_ARGUMENT: case DP_VERIFY_BUDGET: return 2;
    case DP_VERIFY_UNSUPPORTED: return 3;
    case DP_VERIFY_CONFIRMATION: return 5;
    case DP_VERIFY_SKIPPED: case DP_VERIFY_THERMAL: return 6;
    case DP_VERIFY_MISMATCH: return 7;
    case DP_VERIFY_CANCELLED: return 130;
    default: return 4;
    }
}
typedef struct verify_context {
    const dp_verify_backend *backend; dp_verify_report *report; dp_verify_pass *pass;
    uint32_t pass_number, diagnostic_used;
    uint64_t last_clock, temperature_clock, progress_clock;
    bool clock_started, temperature_sampled;
    unsigned char *actual,*expected;
    dp_verify_fault last_fault;
} verify_context;
static bool fail(verify_context *c, dp_verify_outcome outcome, uint32_t error)
{
    if (outcome==DP_VERIFY_OK || outcome==DP_VERIFY_SKIPPED) { outcome=DP_VERIFY_SETUP; }
    c->last_fault.outcome=outcome; c->last_fault.windows_error=error;
    if (c->report->primary_outcome==DP_VERIFY_OK) { c->report->primary_outcome=outcome; c->report->windows_error=error; }
    else if (outcome!=c->report->primary_outcome && c->report->secondary_outcome==DP_VERIFY_SKIPPED) { c->report->secondary_outcome=outcome; c->report->secondary_windows_error=error; }
    if (c->pass!=NULL && c->pass->outcome==DP_VERIFY_OK) { c->pass->outcome=outcome; c->pass->windows_error=error; }
    return false;
}
static bool clock_value(verify_context *c, uint64_t *ticks)
{
    if (!c->backend->clock(c->backend->context,ticks) || (c->clock_started && *ticks<c->last_clock)) { return fail(c,DP_VERIFY_SETUP,ERROR_INVALID_DATA); }
    c->clock_started=true; c->last_clock=*ticks; return true;
}
static bool checkpoint(verify_context *c, bool write, uint64_t offset)
{
    dp_verify_report *r=c->report; uint64_t now;
    if (c->backend->cancelled(c->backend->context)) { return fail(c,DP_VERIFY_CANCELLED,ERROR_OPERATION_ABORTED); }
    if (!clock_value(c,&now)) { return false; }
    if (r->options.temperature_limit && (!c->temperature_sampled || (now-c->temperature_clock)/r->frequency>=r->options.temperature_interval)) {
        memset(&r->temperature,0,sizeof(r->temperature)); r->temperature.state=DP_HEALTH_UNAVAILABLE;
        if (r->temperature_polls==UINT64_MAX) { return fail(c,DP_VERIFY_SETUP,ERROR_ARITHMETIC_OVERFLOW); }
        ++r->temperature_polls;
        bool ok=c->backend->temperature!=NULL && c->backend->temperature(c->backend->context,&r->temperature);
        if (!clock_value(c,&now)) { return false; }
        c->temperature_clock=now; c->temperature_sampled=true;
        if (c->backend->cancelled(c->backend->context)) { return fail(c,DP_VERIFY_CANCELLED,ERROR_OPERATION_ABORTED); }
        if (!ok || !dp_health_temperature_valid(&r->temperature)) {
            if (r->temperature.state==DP_HEALTH_AVAILABLE) { r->temperature.state=DP_HEALTH_INVALID; }
            return fail(c,DP_VERIFY_MONITOR,r->temperature.windows_error ? r->temperature.windows_error : ERROR_NOT_READY);
        }
        ++r->temperature_valid_samples;
        if (r->temperature.kelvin>r->maximum_kelvin) { r->maximum_kelvin=r->temperature.kelvin; }
        if ((uint32_t)r->temperature.kelvin*100>=r->options.temperature_limit*100+27315) { return fail(c,DP_VERIFY_THERMAL,0); }
    }
    if (c->backend->progress!=NULL && (offset==0 || offset==r->options.size || (now-c->progress_clock)/r->frequency>=1)) {
        if (!c->backend->progress(c->backend->context,c->pass_number,write,offset,r->options.size)) { return fail(c,c->backend->cancelled(c->backend->context) ? DP_VERIFY_CANCELLED : DP_VERIFY_OUTPUT,ERROR_WRITE_FAULT); }
        c->progress_clock=now;
    }
    return true;
}
static bool make_pattern(verify_context *c, void *buffer, uint64_t offset, uint32_t length)
{
    uint64_t begin,end;
    if (!clock_value(c,&begin)) { return false; }
    if (!dp_verify_pattern(buffer,length,offset,c->report->options.seed,c->pass_number,DP_VERIFY_PATTERN_VERSION)) { return fail(c,DP_VERIFY_SETUP,ERROR_INVALID_DATA); }
    if (!clock_value(c,&end)) { return false; }
    c->pass->generation_seconds+=(double)(end-begin)/(double)c->report->frequency; return true;
}
static bool transfer(verify_context *c, bool write, uint64_t offset, uint32_t length, bool diagnostic)
{
    dp_verify_pass *p=c->pass; dp_verify_report *r=c->report;
    uint64_t begin,end; bool timed;
    if (!checkpoint(c,write,offset)) { return false; }
    if (write) {
        if (!dp_verify_reserve(&r->writes,length)) { return fail(c,DP_VERIFY_BUDGET,ERROR_DISK_FULL); }
        p->write_reserved+=length;
    }
    if (!clock_value(c,&begin)) { return false; }
    dp_verify_transfer io=c->backend->transfer(c->backend->context,write,offset,c->actual,length);
    timed=clock_value(c,&end);
    if (io.issued) {
        if (write) { r->writes.attempted+=length; p->write_attempted+=length; }
        else if (diagnostic) { ++p->reread_requests; }
        else { p->read_attempted+=length; }
    }
    if (io.bytes>length || (!io.issued && io.bytes!=0)) {
        r->invalid_transfer_count=true; return fail(c,write ? DP_VERIFY_WRITE_IO : DP_VERIFY_READ_IO,ERROR_INVALID_DATA);
    }
    if (write) {
        r->writes.transferred+=io.bytes; p->write_transferred+=io.bytes;
        if (io.issued && io.success && io.bytes==length) { r->writes.successful+=length; p->written+=length; }
    } else if (diagnostic) { p->reread_transferred+=io.bytes; }
    else { p->read_transferred+=io.bytes; if (io.issued && io.success && io.bytes==length) { p->read_complete+=length; } }
    if (!timed) { return false; }
    if (io.issued && !diagnostic) {
        dp_scan_options statistics={0}; statistics.threshold_count=4; statistics.thresholds[0]=1; statistics.thresholds[1]=10;
        statistics.thresholds[2]=100; statistics.thresholds[3]=1000;
        if (!dp_scan_latency_add(write ? &p->write_latency : &p->read_latency,end-begin,r->frequency,&statistics)) { return fail(c,DP_VERIFY_SETUP,ERROR_ARITHMETIC_OVERFLOW); }
    }
    if (!io.issued || !io.success) {
        if (c->backend->cancelled(c->backend->context)) { return fail(c,DP_VERIFY_CANCELLED,ERROR_OPERATION_ABORTED); }
        return fail(c,io.fault.outcome,io.fault.windows_error);
    }
    if (io.bytes!=length) { return fail(c,write ? DP_VERIFY_PARTIAL_WRITE : DP_VERIFY_PARTIAL_READ,io.fault.windows_error); }
    return true;
}
static void diagnostic_reads(verify_context *c, uint64_t offset, uint32_t length)
{
    for (uint32_t attempt=0; attempt<c->report->options.rereads && c->diagnostic_used<c->report->options.max_rereads; ++attempt) {
        ++c->diagnostic_used;
        SecureZeroMemory(c->actual,length);
        if (!transfer(c,false,offset,length,true)) { ++c->pass->reread_errors; c->pass->reread_stop=c->last_fault.outcome; c->pass->reread_error=c->last_fault.windows_error; break; }
        c->pass->reread_stop=DP_VERIFY_OK;
        for (uint32_t i=0; i<length; ++i) {
            if (c->actual[i]==c->expected[i]) { ++c->pass->reread_matching; } else { ++c->pass->reread_mismatched; }
        }
        /* Never update primary compared/matching counters or clear the original failure. */
    }
}
static bool write_pass(verify_context *c)
{
    uint64_t begin,end; dp_verify_fault fault={0}; bool ok=true;
    if (!clock_value(c,&begin)) { return false; }
    for (uint64_t offset=0; offset<c->report->options.size; ) {
        uint32_t count=(uint32_t)((c->report->options.size-offset)<c->report->options.block_size ? c->report->options.size-offset : c->report->options.block_size);
        if (!checkpoint(c,true,offset) || !make_pattern(c,c->actual,offset,count) || !transfer(c,true,offset,count,false)) { ok=false; break; }
        offset+=count;
    }
    if (clock_value(c,&end)) { c->pass->write_seconds=(double)(end-begin)/(double)c->report->frequency; } else { ok=false; }
    if (!ok || !checkpoint(c,true,c->report->options.size)) { return false; }
    if (!c->backend->validate(c->backend->context,c->report->options.size,&fault)) { return fail(c,fault.outcome,fault.windows_error); }
    if (!clock_value(c,&begin)) { return false; }
    c->pass->flush_attempted=true;
    ok=c->backend->flush(c->backend->context,&fault);
    if (!clock_value(c,&end)) { return false; }
    c->pass->flush_seconds=(double)(end-begin)/(double)c->report->frequency;
    if (!ok) { return fail(c,c->backend->cancelled(c->backend->context) ? DP_VERIFY_CANCELLED : fault.outcome,fault.windows_error); }
    c->pass->flushed=true;
    if (!checkpoint(c,true,c->report->options.size)) { return false; }
    c->pass->reopen_attempted=true;
    if (!c->backend->reopen(c->backend->context,&fault)) { return fail(c,c->backend->cancelled(c->backend->context) ? DP_VERIFY_CANCELLED : fault.outcome,fault.windows_error); }
    c->pass->reopened=true; return true;
}
static bool read_pass(verify_context *c)
{
    uint64_t begin,end; bool ok=true; dp_verify_fault fault={0};
    if (!clock_value(c,&begin)) { return false; }
    for (uint64_t offset=0; offset<c->report->options.size; ) {
        uint32_t count=(uint32_t)((c->report->options.size-offset)<c->report->options.block_size ? c->report->options.size-offset : c->report->options.block_size);
        SecureZeroMemory(c->actual,c->report->options.block_size);
        if (!make_pattern(c,c->expected,offset,count) || !transfer(c,false,offset,count,false)) { ok=false; break; }
        uint64_t compare_start,compare_end;
        if (!clock_value(c,&compare_start)) { ok=false; break; }
        bool compared=dp_verify_compare(c->report,c->pass,c->pass_number,offset,c->actual,c->expected,count);
        if (compared && c->pass->has_mismatch) { (void)fail(c,DP_VERIFY_MISMATCH,0); }
        if (!clock_value(c,&compare_end)) { ok=false; break; }
        c->pass->comparison_seconds+=(double)(compare_end-compare_start)/(double)c->report->frequency;
        if (!compared) { ok=fail(c,DP_VERIFY_SETUP,ERROR_INVALID_DATA); break; }
        if (c->pass->has_mismatch) {
            diagnostic_reads(c,offset,count); ok=false; break;
        }
        offset+=count;
    }
    if (clock_value(c,&end)) { c->pass->read_seconds=(double)(end-begin)/(double)c->report->frequency; } else { ok=false; }
    if (!ok || !checkpoint(c,false,c->report->options.size)) { return false; }
    if (!c->backend->validate(c->backend->context,c->report->options.size,&fault)) { return fail(c,fault.outcome,fault.windows_error); }
    return true;
}
void dp_verify_execute(const dp_verify_options *o, const dp_verify_backend *b, dp_verify_report *r)
{
    verify_context c={0}; uint64_t planned=0; bool any_open=false;
    memset(r,0,sizeof(*r)); r->options=*o; r->writes.limit=o->max_write; r->skipped_passes=o->passes;
    r->outcome=r->primary_outcome=DP_VERIFY_OK; r->cleanup_verified=true;
    c.backend=b; c.report=r;
    if (!dp_verify_plan(o,&planned)) {
        bool insufficient=dp_u64_multiply(o->size,o->passes,&planned) && o->max_write<planned;
        r->writes.planned=insufficient ? planned : 0;
        r->outcome=r->primary_outcome=insufficient ? DP_VERIFY_BUDGET : DP_VERIFY_ARGUMENT; goto finish;
    }
    r->writes.planned=planned;
    if (!o->confirmed) { r->outcome=r->primary_outcome=DP_VERIFY_CONFIRMATION; goto finish; }
    if (b==NULL || !b->frequency || b->open==NULL || b->transfer==NULL || b->flush==NULL || b->reopen==NULL ||
        b->validate==NULL || b->close==NULL || b->clock==NULL || b->cancelled==NULL) { r->outcome=r->primary_outcome=DP_VERIFY_SETUP; goto finish; }
    r->frequency=b->frequency;
    for (uint32_t pass=1; pass<=o->passes; ++pass) {
        dp_verify_fault fault={0}; void *allocation=NULL; uint64_t stride=0,allocation_size,address;
        dp_verify_pass *p=&r->passes[pass-1]; c.pass=p; c.pass_number=pass; p->attempted=true; p->outcome=DP_VERIFY_OK;
        ++r->attempted_passes; --r->skipped_passes;
        if (b->cancelled(b->context)) { p->cleanup_verified=true; (void)fail(&c,DP_VERIFY_CANCELLED,ERROR_OPERATION_ABORTED); break; }
        bool opened=b->open(b->context,o,&r->writes,pass,&r->target,p->temporary_path,640,&fault);
        p->created=p->temporary_path[0]!=0;
        if (!opened) { (void)fail(&c,b->cancelled(b->context) ? DP_VERIFY_CANCELLED : fault.outcome,fault.windows_error); }
        else {
            any_open=true;
            if (!o->no_health && !r->before.attempted && b->health!=NULL) {
                b->health(b->context,&r->before,&r->before_health_cleanup_error);
                if (r->before_health_cleanup_error) { (void)fail(&c,DP_VERIFY_CLEANUP,r->before_health_cleanup_error); r->cleanup_verified=false; }
            }
            if (p->outcome!=DP_VERIFY_OK) { /* A failed health-handle close also blocks data writes. */ }
            else if (!dp_is_power_of_two(r->target.alignment.request_alignment) || r->target.alignment.request_alignment<512 || r->target.alignment.request_alignment>DP_MIB ||
                !dp_is_power_of_two(r->target.alignment.buffer_alignment) || r->target.alignment.buffer_alignment>DP_MIB ||
                !dp_is_aligned(o->size,r->target.alignment.request_alignment) || !dp_is_aligned(o->block_size,r->target.alignment.request_alignment) ||
                !dp_align_up(o->block_size,r->target.alignment.buffer_alignment,&stride) ||
                !dp_u64_multiply(stride,2,&allocation_size) || !dp_u64_add(allocation_size,r->target.alignment.buffer_alignment-1,&allocation_size) ||
                allocation_size>34*DP_MIB) { (void)fail(&c,DP_VERIFY_SETUP,ERROR_ARITHMETIC_OVERFLOW); }
            else {
                allocation=VirtualAlloc(NULL,(SIZE_T)allocation_size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
                if (allocation==NULL || !dp_align_up((uint64_t)(uintptr_t)allocation,r->target.alignment.buffer_alignment,&address)) { (void)fail(&c,DP_VERIFY_SETUP,ERROR_NOT_ENOUGH_MEMORY); }
                else {
                    c.actual=(unsigned char *)(uintptr_t)address; c.expected=c.actual+(size_t)stride;
                    if (write_pass(&c)) {
                        SecureZeroMemory(c.actual,(SIZE_T)(2*stride)); /* Expected read data is generated independently in the other buffer. */
                        (void)read_pass(&c);
                    }
                    SecureZeroMemory(c.actual,(SIZE_T)(2*stride));
                }
            }
        }
        bool released=true; uint32_t release_error=0;
        if (allocation!=NULL && !VirtualFree(allocation,0,MEM_RELEASE)) { released=false; release_error=GetLastError(); (void)fail(&c,DP_VERIFY_CLEANUP,release_error); }
        c.actual=c.expected=NULL;
        bool closed=b->close(b->context,&fault); p->cleanup_verified=closed && released;
        if (!p->cleanup_verified) { p->cleanup_error=closed ? release_error : fault.windows_error; r->cleanup_verified=false; }
        if (p->written==o->size && p->flushed && p->reopened && p->compared==o->size) { ++r->completed_passes; }
        if (p->outcome==DP_VERIFY_OK && p->cleanup_verified && p->matching==o->size && p->written==o->size && p->flushed && p->reopened) { ++r->successful_passes; }
        else {
            if (p->outcome==DP_VERIFY_OK) { (void)fail(&c,p->cleanup_verified ? DP_VERIFY_SETUP : DP_VERIFY_CLEANUP,p->cleanup_error); }
            break;
        }
    }
    if (any_open && r->cleanup_verified && !o->no_health && b->health!=NULL && !b->cancelled(b->context)) {
        b->health(b->context,&r->after,&r->after_health_cleanup_error);
        if (r->after_health_cleanup_error) { r->cleanup_verified=false; }
    }
    r->failed_passes=r->attempted_passes-r->successful_passes;
    r->outcome=!r->cleanup_verified ? DP_VERIFY_CLEANUP : r->primary_outcome;
    if (r->outcome==DP_VERIFY_OK && (r->successful_passes!=o->passes || r->matching!=planned || r->mismatched!=0 || r->invalid_transfer_count)) { r->outcome=DP_VERIFY_SETUP; }
finish:
    r->exit_code=dp_verify_exit(r->outcome);
}
