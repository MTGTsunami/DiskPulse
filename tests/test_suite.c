#include "suite.h"
#include "test.h"
#include <math.h>
#include <string.h>

int main(void)
{
    dp_config config;
    dp_suite_report report;
    char error[256];
    const wchar_t *args[] = {L"diskpulse", L"--profile", L"all", L"--repetitions", L"2"};
    CHECK(dp_parse_cli(5, args, &config, error, sizeof(error)) == DP_CLI_RUN);
    CHECK(config.all_profiles && config.repetitions == 2);
    CHECK(dp_suite_plan(&config, &report, error, sizeof(error)));
    CHECK(report.result_count == 16 && report.results[0].queue_depth == 8);
    CHECK(report.results[0].block_size == DP_MIB && !report.results[0].write);
    CHECK(report.results[1].write && report.results[2].repetition == 2);
    CHECK(report.results[8].profile_index == 2 && report.results[8].queue_depth == 32 && report.results[8].block_size == 4096);
    config.synchronous = true;
    CHECK(!dp_suite_plan(&config, &report, error, sizeof(error)));
    config.queue_depth = 1; config.queue_override = true;
    CHECK(dp_suite_plan(&config, &report, error, sizeof(error)));
    CHECK(report.results[0].queue_depth == 1 && report.results[8].queue_depth == 1);
    config.threads = 2;
    CHECK(!dp_suite_plan(&config, &report, error, sizeof(error)));
    config.threads = 1; config.repetitions = 10;
    CHECK(dp_suite_plan(&config, &report, error, sizeof(error)) && report.result_count == 80);
    config.repetitions = 11;
    CHECK(!dp_suite_plan(&config, &report, error, sizeof(error)));
    config.repetitions = 0;
    CHECK(!dp_suite_plan(&config, &report, error, sizeof(error)));

    memset(&report, 0, sizeof(report));
    report.result_count = 3;
    for (size_t index = 0; index < 3; ++index) {
        report.results[index].measurement.has_metrics = true;
        report.results[index].measurement_attempted = true;
        report.results[index].measurement.stop = DP_STOP_DURATION;
        report.results[index].status = DP_RUN_COMPLETE;
        report.results[index].repetition = (uint32_t)index + 1;
    }
    report.results[0].measurement.metrics = (dp_metrics){.total_bytes = 1000, .completed_operations = 10,
        .elapsed_seconds = 1, .mean_latency_us = 100, .min_latency_us = 10, .max_latency_us = 200,
        .p99_latency_us = 190};
    report.results[1].measurement.metrics = (dp_metrics){.total_bytes = 9000, .completed_operations = 90,
        .elapsed_seconds = 3, .mean_latency_us = 200, .min_latency_us = 20, .max_latency_us = 400,
        .p99_latency_us = 390};
    report.results[2].status = DP_RUN_LIMITED_BUDGET;
    report.results[2].measurement.stop = DP_STOP_BUDGET;
    report.results[2].measurement.metrics = (dp_metrics){.total_bytes = 9999999, .completed_operations = 9999,
        .elapsed_seconds = 0.001, .mean_latency_us = 1};
    dp_suite_aggregate(&report);
    CHECK(report.aggregate_count == 1 && !report.complete);
    CHECK(report.aggregates[0].included == 2 && report.aggregates[0].planned == 3);
    CHECK(report.aggregates[0].metrics.total_bytes == 10000 && report.aggregates[0].metrics.completed_operations == 100);
    CHECK(report.aggregates[0].metrics.elapsed_seconds == 4 && report.aggregates[0].metrics.iops == 25);
    CHECK(fabs(report.aggregates[0].metrics.megabytes_per_second - 0.0025) < 1e-12);
    CHECK(report.aggregates[0].metrics.mean_latency_us == 190);
    CHECK(report.aggregates[0].metrics.min_latency_us == 10 && report.aggregates[0].metrics.max_latency_us == 400);
    CHECK(report.aggregates[0].metrics.p99_latency_us == 0); /* Never average percentiles. */
    report.results[0].status = DP_RUN_SKIPPED_BUDGET; report.results[1].status = DP_RUN_ERROR;
    dp_suite_aggregate(&report);
    CHECK(report.aggregates[0].included == 0 && report.aggregates[0].metrics.elapsed_seconds == 0);
    return EXIT_SUCCESS;
}
