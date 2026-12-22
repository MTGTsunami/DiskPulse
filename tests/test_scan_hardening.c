#include "test.h"
#include "scan_fixture.h"
#include <fcntl.h>
#include <io.h>

typedef struct protection_fake {
    uint64_t ticks, calls, read_ticks, poll_ticks, sleeps, jump_ticks, starts[64], seen_roots;
    uint64_t authorized_start, authorized_end;
    uint32_t error, mode, polls, hot_poll, failed_poll, mismatched_poll;
    uint16_t temperature;
    bool cancel, cancel_wait, cancel_poll, outside, first_read_slow;
} protection_fake;
static bool controlled_read(void *opaque, uint64_t offset, void *buffer, uint32_t length, uint32_t *bytes, uint32_t *error)
{
    protection_fake *f=opaque;
    bool fail=f->mode==1;
    if (offset<f->authorized_start || offset>=f->authorized_end || length>f->authorized_end-offset) { f->outside=true; }
    if (f->calls<64) { f->starts[f->calls]=f->ticks; }
    ++f->calls; if (!f->first_read_slow || f->calls==1) { f->ticks+=f->read_ticks; }
    uint64_t root=(offset-f->authorized_start)/4096;
    if (f->mode==2 && length==4096 && root<64 && (f->seen_roots&(UINT64_C(1)<<root))==0) {
        f->seen_roots|=UINT64_C(1)<<root; fail=true;
    }
    if (f->mode==3) { fail=root!=2; } /* A successful initial block resets the run. */
    if (fail) { *bytes=0; *error=f->error; return false; }
    memset(buffer,0x42,length); *bytes=length; *error=0; return true;
}
static bool controlled_clock(void *opaque, uint64_t *ticks) { *ticks=((protection_fake*)opaque)->ticks; return true; }
static bool controlled_cancel(void *opaque) { return ((protection_fake*)opaque)->cancel; }
static void controlled_sleep(void *opaque, uint32_t ms)
{
    protection_fake *f=opaque; ++f->sleeps;
    f->ticks+=f->jump_ticks ? f->jump_ticks : ms;
    if (f->cancel_wait) { f->cancel=true; }
}
static bool controlled_temperature(void *opaque, dp_health_temperature *result)
{
    protection_fake *f=opaque; ++f->polls; f->ticks+=f->poll_ticks; memset(result,0,sizeof(*result));
    result->property=49; result->state=DP_HEALTH_AVAILABLE; result->identity_verified=true; result->value_reported=true;
    result->kelvin=f->hot_poll && f->polls>=f->hot_poll ? 339 : f->temperature;
    if (f->failed_poll && f->polls>=f->failed_poll) { result->state=DP_HEALTH_UNAVAILABLE; result->value_reported=false; result->windows_error=ERROR_NOT_SUPPORTED; return false; }
    if (f->mismatched_poll==f->polls) { result->identity_verified=false; }
    if (f->cancel_poll) { f->cancel=true; result->windows_error=ERROR_OPERATION_ABORTED; return false; }
    return true;
}
static void setup(dp_scan_options *options, dp_scan_target *target, dp_scan_backend *backend, protection_fake *fake, uint64_t length)
{
    scan_fake unused;
    scan_fixture(options,target,backend,&unused); memset(fake,0,sizeof(*fake));
    options->length=target->capacity=length; fake->authorized_end=length;
    fake->error=ERROR_CRC; fake->temperature=300;
    backend->context=fake; backend->read=controlled_read; backend->clock=controlled_clock; backend->cancelled=controlled_cancel;
    backend->sleep=controlled_sleep; backend->temperature=controlled_temperature;
}
int main(int argc, char *argv[])
{
    dp_scan_options options; dp_scan_target target; dp_scan_backend backend; protection_fake fake;
    dp_scan_report *report=calloc(1,sizeof(*report)); CHECK(report!=NULL);
    if (argc==2) {
        setup(&options,&target,&backend,&fake,8192); options.temperature_limit=65; options.temperature_interval=1; fake.hot_poll=1;
        dp_scan_execute(&options,&target,&backend,report); report->cleanup.state=DP_SCAN_CLEANUP_CLOSED; report->cleanup.opened=report->cleanup.closed=1;
        CHECK(report->status==DP_SCAN_THERMAL_STOP && report->good_bytes==0 && fake.calls==0);
        if (strcmp(argv[1],"--text")==0) { CHECK(dp_scan_print(report,stdout)); }
        else {
            char *text=malloc(DP_SCAN_EXPORT_CAPACITY); size_t length; CHECK(text!=NULL);
            CHECK(dp_scan_serialize(report,strcmp(argv[1],"--json")==0 ? DP_OUTPUT_JSON : DP_OUTPUT_CSV,text,DP_SCAN_EXPORT_CAPACITY,&length));
            CHECK(_setmode(_fileno(stdout),_O_BINARY)!=-1 && fwrite(text,1,length,stdout)==length); free(text);
        }
        free(report); return EXIT_SUCCESS;
    }
    const uint32_t errors[]={ERROR_CRC,ERROR_READ_FAULT,ERROR_TIMEOUT,ERROR_IO_DEVICE};
    for (size_t index=0; index<4; ++index) {
        setup(&options,&target,&backend,&fake,4096*1024); fake.mode=1; fake.error=errors[index];
        dp_scan_execute(&options,&target,&backend,report);
        CHECK(report->status==DP_SCAN_ERROR_LIMIT && report->exit_code==DP_EXIT_INCOMPLETE && fake.calls==16 && !fake.outside);
        CHECK(report->consecutive_initial_errors==16 && report->peak_consecutive_initial_errors==16 && report->initial_read_errors==16);
        CHECK(report->attempted_bytes==16*4096 && report->read_errors==16 && report->good_bytes==0);
        CHECK(report->unreadable_bytes+report->unverified_bytes==16*4096 && report->current_offset==16*4096);
    }
    setup(&options,&target,&backend,&fake,4096*7); fake.mode=3; options.max_consecutive_errors=3;
    dp_scan_execute(&options,&target,&backend,report);
    CHECK(report->status==DP_SCAN_ERROR_LIMIT && fake.calls==6 && report->good_bytes==4096 && report->unreadable_bytes==5*4096 && report->current_offset==6*4096);
    setup(&options,&target,&backend,&fake,4096*32); fake.mode=2; options.retries=1; options.max_extra_requests=64;
    dp_scan_execute(&options,&target,&backend,report);
    CHECK(report->status==DP_SCAN_ERROR_LIMIT && fake.calls==31 && report->retries==15 && report->good_bytes==15*4096 && report->unreadable_bytes==4096);
    setup(&options,&target,&backend,&fake,4096*32); fake.mode=2; options.subdivide=true; options.max_extra_requests=64;
    dp_scan_execute(&options,&target,&backend,report);
    CHECK(report->status==DP_SCAN_ERROR_LIMIT && fake.calls==46 && report->subdivision_requests==30 && report->good_bytes==15*4096 && !fake.outside);
    setup(&options,&target,&backend,&fake,8192); fake.mode=1; options.max_consecutive_errors=1;
    dp_scan_execute(&options,&target,&backend,report); CHECK(fake.calls==1 && report->status==DP_SCAN_ERROR_LIMIT);

    /* Strict cumulative admission includes first, final and repeated requests. */
    setup(&options,&target,&backend,&fake,4096); options.rate_limit=DP_MIB;
    dp_scan_execute(&options,&target,&backend,report);
    CHECK(fake.starts[0]==4 && report->elapsed_seconds==.004 && report->status==DP_SCAN_COMPLETED);
    setup(&options,&target,&backend,&fake,8192); options.rate_limit=DP_MIB;
    dp_scan_execute(&options,&target,&backend,report); CHECK(fake.starts[0]==4 && fake.starts[1]==8 && fake.ticks==8);
    setup(&options,&target,&backend,&fake,8192); options.rate_limit=DP_MIB; options.retries=1; fake.mode=2;
    dp_scan_execute(&options,&target,&backend,report);
    CHECK(fake.calls==4 && fake.starts[3]==16 && report->attempted_bytes==16384 && report->good_bytes==8192);
    setup(&options,&target,&backend,&fake,4096); options.rate_limit=DP_MIB; options.subdivide=true; fake.mode=2;
    dp_scan_execute(&options,&target,&backend,report); CHECK(fake.calls==3 && fake.starts[2]==8 && report->good_bytes==4096);
    setup(&options,&target,&backend,&fake,DP_MIB); options.block_size=(uint32_t)DP_MIB; options.rate_limit=DP_MIB; fake.cancel_wait=true;
    dp_scan_execute(&options,&target,&backend,report);
    CHECK(report->status==DP_SCAN_CANCELLED && fake.calls==0 && report->attempted_bytes==0 && report->unverified_bytes==0 && fake.sleeps==1);
    setup(&options,&target,&backend,&fake,3*4096); options.rate_limit=DP_MIB; fake.read_ticks=100; fake.first_read_slow=true;
    dp_scan_execute(&options,&target,&backend,report); CHECK(fake.starts[0]==4 && fake.starts[1]==104 && fake.starts[2]==108); /* Slow reads cover one next request, not a saved burst. */
    setup(&options,&target,&backend,&fake,512); options.rate_limit=DP_MIB; backend.frequency=UINT64_MAX; fake.jump_ticks=UINT64_C(1)<<53;
    dp_scan_execute(&options,&target,&backend,report);
    CHECK(report->status==DP_SCAN_COMPLETED && fake.calls==1 && fake.starts[0]==(UINT64_C(1)<<53)); /* ceil(512*(2^64-1)/2^20). */
    setup(&options,&target,&backend,&fake,4096); options.rate_limit=3*DP_MIB; backend.frequency=UINT64_MAX; fake.jump_ticks=UINT64_C(24019198012642646);
    dp_scan_execute(&options,&target,&backend,report);
    CHECK(report->status==DP_SCAN_COMPLETED && fake.calls==1 && fake.starts[0]==UINT64_C(24019198012642646)); /* Independently calculated ceil((2^64-1)/768). */
    setup(&options,&target,&backend,&fake,2*DP_MIB); options.block_size=(uint32_t)(2*DP_MIB); options.rate_limit=DP_MIB; backend.frequency=UINT64_MAX;
    dp_scan_execute(&options,&target,&backend,report); CHECK(fake.calls==0 && report->status==DP_SCAN_FAILED && report->error==ERROR_ARITHMETIC_OVERFLOW);

    setup(&options,&target,&backend,&fake,8192); fake.read_ticks=6000;
    dp_scan_execute(&options,&target,&backend,report); CHECK(fake.polls==0 && report->status==DP_SCAN_COMPLETED); /* Explicit opt-in. */
    setup(&options,&target,&backend,&fake,8192); options.temperature_limit=65; fake.hot_poll=1;
    dp_scan_execute(&options,&target,&backend,report);
    CHECK(report->status==DP_SCAN_THERMAL_STOP && report->exit_code==DP_EXIT_INCOMPLETE && fake.calls==0 && report->read_errors==0 && report->temperature.kelvin==339);
    setup(&options,&target,&backend,&fake,8192); options.temperature_limit=65; fake.temperature=338;
    dp_scan_execute(&options,&target,&backend,report); CHECK(report->status==DP_SCAN_COMPLETED && fake.polls==1 && fake.calls==2); /* 64.85 C, below 65. */
    setup(&options,&target,&backend,&fake,4096); options.temperature_limit=65; fake.read_ticks=10; fake.poll_ticks=100;
    dp_scan_execute(&options,&target,&backend,report);
    CHECK(report->status==DP_SCAN_COMPLETED && fake.polls==1 && report->elapsed_seconds==.110 && report->latency.sum_ticks==10 && report->temperature_last_elapsed==.100);
    for (unsigned int scenario=0; scenario<6; ++scenario) {
        setup(&options,&target,&backend,&fake,8192); options.temperature_limit=65;
        if (scenario==0) { fake.failed_poll=1; }
        if (scenario==1) { fake.mismatched_poll=1; }
        if (scenario==2) { fake.temperature=0; }
        if (scenario==3) { fake.temperature=UINT16_MAX; }
        if (scenario==4) { backend.temperature=NULL; }
        if (scenario==5) { fake.cancel_poll=true; }
        dp_scan_execute(&options,&target,&backend,report);
        CHECK(fake.calls==0 && report->read_errors==0 && report->good_bytes==0 && report->unverified_bytes==0);
        CHECK(report->status==(scenario==5 ? DP_SCAN_CANCELLED : DP_SCAN_MONITOR_FAILED));
    }
    for (unsigned int unavailable=0; unavailable<2; ++unavailable) {
        setup(&options,&target,&backend,&fake,3*4096); options.temperature_limit=65; options.temperature_interval=1; fake.read_ticks=600;
        if (unavailable) { fake.failed_poll=2; } else { fake.hot_poll=2; }
        dp_scan_execute(&options,&target,&backend,report);
        CHECK(fake.calls==2 && fake.polls==2 && report->good_bytes==8192 && report->unverified_bytes==0 && report->read_errors==0);
        CHECK(report->status==(unavailable ? DP_SCAN_MONITOR_FAILED : DP_SCAN_THERMAL_STOP));
    }
    setup(&options,&target,&backend,&fake,2*DP_MIB); options.block_size=(uint32_t)(2*DP_MIB); options.rate_limit=DP_MIB;
    options.temperature_limit=65; options.temperature_interval=1; fake.hot_poll=2;
    dp_scan_execute(&options,&target,&backend,report);
    CHECK(report->status==DP_SCAN_THERMAL_STOP && fake.calls==0 && fake.polls==2 && fake.ticks==1000); /* Poll during pacing waits. */
    setup(&options,&target,&backend,&fake,4096); options.temperature_limit=65; options.temperature_interval=1; fake.hot_poll=2; fake.read_ticks=6000;
    dp_scan_execute(&options,&target,&backend,report);
    CHECK(report->status==DP_SCAN_THERMAL_STOP && fake.calls==1 && fake.polls==2 && report->good_bytes==4096 && fake.ticks==6000); /* A blocked last read delays the final due poll. */
    free(report);
    (void)puts("SCAN_HARDENING_WRITES=0; RAW_DEVICE_READS=0; LIVE_HEALTH_QUERIES=0 (mocks only)");
    return EXIT_SUCCESS;
}
