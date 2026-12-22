#include "report.h"
#include "test.h"
#include <string.h>

int main(void)
{
    dp_config config;
    dp_suite_report report;
    char error[256];
    char *buffer = malloc(DP_EXPORT_CAPACITY);
    size_t length;
    char small[32];
    CHECK(buffer != NULL);
    dp_config_defaults(&config);
    config.all_profiles = true; config.repetitions = 10;
    (void)swprintf(config.directory, 260, L"C:\\Users\\PRIVATE_USER\\PRIVATE_PATH");
    CHECK(dp_suite_plan(&config, &report, error, sizeof(error)));
    report.device.disk_count = 1;
    (void)snprintf(report.device.disks[0].model, sizeof(report.device.disks[0].model), "=model,\"quoted\"\r\n");
    report.results[0].status = DP_RUN_COMPLETE;
    report.results[0].measurement_attempted = true;
    report.results[0].measurement.has_metrics = true;
    report.results[0].measurement.metrics = (dp_metrics){.total_bytes = 4096, .completed_operations = 1,
        .elapsed_seconds = 1, .mean_latency_us = 10, .p50_latency_us = 10, .p99_latency_us = 10};
    report.results[0].measurement.stop = DP_STOP_DURATION;
    dp_suite_aggregate(&report);
    CHECK(dp_report_serialize(&report, DP_OUTPUT_JSON, buffer, DP_EXPORT_CAPACITY, &length));
    CHECK(length == strlen(buffer) && length > 1000);
    CHECK(strstr(buffer, "PRIVATE_USER") == NULL && strstr(buffer, "PRIVATE_PATH") == NULL);
    CHECK(strstr(buffer, "=model,\\\"quoted\\\"\\u000d\\u000a") != NULL);
    CHECK(strstr(buffer, "\"p99_latency_us\":null") != NULL);
    CHECK(strstr(buffer, "\"measurement_p99_latency_us\":10") != NULL);
    CHECK(strstr(buffer, "\"total_capacity_bytes\":null") != NULL);
    report.config.synchronous = true;
    CHECK(dp_report_serialize(&report, DP_OUTPUT_JSON, buffer, DP_EXPORT_CAPACITY, &length));
    CHECK(strstr(buffer, "\"measurement_submitted\":null") != NULL);
    report.config.synchronous = false;
    CHECK(!dp_report_serialize(&report, DP_OUTPUT_JSON, small, sizeof(small), &length));
    CHECK(length == 0 && small[0] == '\0');
    CHECK(dp_report_serialize(&report, DP_OUTPUT_CSV, buffer, DP_EXPORT_CAPACITY, &length));
    CHECK(strstr(buffer, "record_type,profile,repetition,workload,item,field,value\r\n") == buffer);
    CHECK(strstr(buffer, "\"'=model,\"\"quoted\"\"\r\n\"") != NULL);
    CHECK(strstr(buffer, "PRIVATE_USER") == NULL);
    CHECK(strstr(buffer, "\"aggregate\"") != NULL && strstr(buffer, "\"result\"") != NULL);
    (void)snprintf(report.device.disks[0].model, sizeof(report.device.disks[0].model), "  =SUM(1,2)");
    CHECK(dp_report_serialize(&report, DP_OUTPUT_CSV, buffer, DP_EXPORT_CAPACITY, &length));
    CHECK(strstr(buffer, "\"'  =SUM(1,2)\"") != NULL);
    CHECK(dp_report_serialize(&report, DP_OUTPUT_JSON, buffer, DP_EXPORT_CAPACITY, &length));
    CHECK(strstr(buffer, "\"model\":\"  =SUM(1,2)\"") != NULL);
    free(buffer);
    return EXIT_SUCCESS;
}
