#include "test.h"
#include "scan_fixture.h"
#include "utils.h"

static scan_fake fake;
static unsigned int snapshots, closes;
static bool fake_open_scan(const dp_scan_options *options, dp_cancel *cancel, dp_scan_target *target,
                           dp_scan_backend *backend, uint32_t *error, char *message, size_t size)
{
    dp_scan_options defaults;
    (void)cancel; (void)message; (void)size;
    scan_fixture(&defaults,target,backend,&fake); target->disk=options->disk;
    *error=0; return true;
}
static bool fake_verify_scan(const dp_scan_options *options, dp_scan_target *target, const dp_scan_backend *backend)
{ (void)options; (void)target; (void)backend; return true; }
static bool fake_close_scan(dp_scan_backend *backend) { backend->context=NULL; ++closes; backend->cleanup.state=DP_SCAN_CLEANUP_CLOSED; backend->cleanup.closed=1; return true; }
static void fake_health(const dp_health_options *options, dp_health_report *report)
{
    static const char *names[] = {"critical_warning","composite_temperature","media_integrity_errors","error_log_entries","available_spare","percentage_used","data_units_read","data_units_written"};
    memset(report,0,sizeof(*report)); report->device_count=1;
    dp_health_device *device=&report->devices[0];
    device->number_verified=true; device->metadata.number=options->disk; device->smart_query.state=DP_HEALTH_AVAILABLE;
    device->smart_query.property=49; device->field_count=DP_SCAN_HEALTH_FIELDS;
    (void)snprintf(device->metadata.model,sizeof(device->metadata.model),"Synthetic SSD");
    for (size_t index=0; index<DP_SCAN_HEALTH_FIELDS; ++index) {
        (void)snprintf(device->fields[index].name,64,"%s",names[index]);
        (void)snprintf(device->fields[index].raw,64,"%u",snapshots);
        (void)snprintf(device->fields[index].value,64,"%u",snapshots);
        device->fields[index].state=DP_HEALTH_AVAILABLE; device->fields[index].unit="fixture count";
    }
    ++snapshots;
}

#define dp_scan_device_open fake_open_scan
#define dp_scan_device_verify fake_verify_scan
#define dp_scan_device_close fake_close_scan
#define dp_health_collect fake_health
#include "../src/scan_run.c"

int main(void)
{
    dp_scan_options options; dp_scan_target target; dp_scan_backend backend;
    scan_fixture(&options,&target,&backend,&fake); options.no_health=false;
    scan_run_context context = {0};
    CHECK(scan_console(CTRL_C_EVENT) && dp_cancelled(&scan_cancel));
    CHECK(!scan_console(CTRL_CLOSE_EVENT)); scan_cancel.requested=0;
    context.options=&options; context.report=calloc(1,sizeof(*context.report)); CHECK(context.report!=NULL);
    CHECK(scan_worker(&context)==0);
    CHECK(context.exit_code==0 && snapshots==2 && closes==1);
    CHECK(context.report->before.valid && context.report->after.valid && context.report->end_identity_verified);
    CHECK(strcmp(context.report->before.fields[2].raw,"0")==0 && strcmp(context.report->after.fields[2].raw,"1")==0);
    CHECK(strcmp(context.report->before.fields[6].name,"data_units_read")==0 && strcmp(context.report->after.fields[7].name,"data_units_written")==0);
    CHECK(strcmp(context.report->after.fields[6].raw,"1")==0 && strcmp(context.report->after.fields[7].raw,"1")==0);
    CHECK(context.report->good_bytes==8192 && context.report->cleanup_verified && !fake.leaked);
    free(context.report);
    (void)puts("SCAN_RUN_TEST_STORAGE_WRITES=0; RAW_DEVICE_READS=0; HEALTH_QUERIES=0 (all backends substituted)");
    return EXIT_SUCCESS;
}
