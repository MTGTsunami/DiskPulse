/* CLI -> actual native scan module (Win32 substitutes) -> worker -> renderer.
 * Failure fixtures never issue a real device call or a sector read. */
#include "scan_device_fixture.h"
static unsigned int health_calls;
static void blocked_health(const dp_health_options *options, dp_health_report *report)
{ (void)options; ++health_calls; memset(report,0,sizeof(*report)); }
#define dp_health_collect blocked_health
#include "../src/scan_run.c"

int main(int argc, char *argv[])
{
    const wchar_t *args[] = {L"diskpulse",L"--scan",L"--disk",L"1",L"--offset",L"0",L"--length",L"64M",
        L"--block-size",L"1M",L"--rate-limit",L"32M",L"--confirm-scan"};
    dp_scan_options options; char error[256];
    scan_run_context context = {0};
    const char *scenario=argc>1 ? argv[1] : "denied";
    CHECK(dp_scan_parse_cli(13,args,&options,error,sizeof(error)) && options.disk==1 && options.length==64*DP_MIB);
    options.no_health=true;
    if (argc>2) { options.output=strcmp(argv[2],"json")==0 ? DP_OUTPUT_JSON : DP_OUTPUT_CSV; }
    if (strcmp(scenario,"denied")==0) { fake.denied=true; }
    else {
        options.length=8192; options.block_size=4096;
        if (strcmp(scenario,"resolution")==0) { options.by_drive=true; options.drive=L'F'; fake.volume=true; fake.resolve_failure=true; }
        else if (strcmp(scenario,"mismatch")==0) { fake.mismatch=true; }
        else if (strcmp(scenario,"topology")==0) { fake.bus=BusTypeRAID; }
        else if (strcmp(scenario,"metadata")==0) { fake.no_metadata=true; }
        else if (strcmp(scenario,"cleanup")==0) { fake.no_metadata=true; fake.close_failure=true; }
        else { CHECK(false); }
    }
    context.options=&options; context.report=calloc(1,sizeof(*context.report)); CHECK(context.report!=NULL);
    CHECK(scan_worker(&context)==0 && health_calls==0 && fake.reads==0 && !fake.unsafe);
    CHECK(context.report->attempted_bytes==0 && context.report->options.disk==1 && !context.report->target.verified);
    CHECK(context.report->status!=DP_SCAN_COMPLETED && context.exit_code!=0);
    if (fake.denied) {
        CHECK(fake.opens==1 && fake.closes==0 && fake.controls==0);
        CHECK(context.report->cleanup.state==DP_SCAN_CLEANUP_NONE_OPENED && context.report->error==ERROR_ACCESS_DENIED);
        CHECK(!context.report->target.disk_resolved && !context.report->target.number_verified);
        CHECK(wcscmp(fake.attempted_path,L"\\\\.\\PhysicalDrive1")==0);
    } else if (fake.resolve_failure) {
        CHECK(fake.opens==0 && context.report->cleanup.state==DP_SCAN_CLEANUP_NONE_OPENED);
        CHECK(!context.report->target.open_attempted && !context.report->target.disk_resolved);
    } else {
        CHECK(fake.opens==1 && fake.closes==1 && context.report->cleanup.opened==1 && context.report->target.disk_resolved);
        CHECK(context.report->cleanup.state==(fake.close_failure ? DP_SCAN_CLEANUP_FAILED : DP_SCAN_CLEANUP_CLOSED));
        if (fake.mismatch) { CHECK(context.report->target.disk==99 && !context.report->target.number_verified); }
        if (fake.close_failure) { CHECK(context.report->cleanup.windows_error==ERROR_INVALID_HANDLE && context.report->error==ERROR_NOT_SUPPORTED && context.exit_code==DP_EXIT_IO); }
    }
    free(context.report);
    return EXIT_SUCCESS; /* Harness success; exported exit_code is the simulated scan's result. */
}
