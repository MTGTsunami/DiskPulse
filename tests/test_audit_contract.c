#include "report.h"
#include "utils.h"
#include "test.h"
#include <fcntl.h>
#include <io.h>
#include <math.h>
#include <string.h>

int main(void)
{
    dp_suite_report report = {0};
    dp_statistics statistics = {0};
    dp_metrics metrics;
    dp_phase_result phase = {0};
    uint64_t tick;
    const uint64_t samples[] = {1, 9, 3, 7};
    HANDLE input, output;
    FILE *stream;
    int descriptor;
    wchar_t long_path[260];
    char encoded[128] = {0};
    DWORD received;
    dp_write_accounting writes = {.limit = 8192, .reserved = 4096};
    uint64_t phase_bytes = 0;
    CHECK(!dp_write_complete(&writes, &phase_bytes, 8192, 4096));
    CHECK(writes.completed == 0 && phase_bytes == 0);
    CHECK(dp_write_complete(&writes, &phase_bytes, 512, 4096));
    CHECK(writes.completed == 512 && phase_bytes == 512);
    CHECK(!dp_write_complete(&writes, &phase_bytes, 4096, 4096));
    CHECK(dp_statistics_init(&statistics, 4));
    for (size_t index = 0; index < 4; ++index) {
        CHECK(dp_statistics_record(&statistics, 1048576, samples[index]) == DP_STATISTICS_OK);
    }
    /* Independent oracle: 4 MiB / 0.5 s = 8 MiB/s = 8.388608 MB/s;
     * sorted ticks [1,3,7,9], 4 Hz => mean 1.25 s, P50 .75 s, P99 2.25 s. */
    CHECK(dp_statistics_summarize(&statistics, 4, 2, &metrics));
    CHECK(metrics.completed_operations == 4 && metrics.elapsed_seconds == 0.5);
    CHECK(metrics.mebibytes_per_second == 8 && fabs(metrics.megabytes_per_second - 8.388608) < 1e-9);
    CHECK(metrics.iops == 8 && metrics.mean_latency_us == 1250000);
    CHECK(metrics.min_latency_us == 250000 && metrics.p50_latency_us == 750000);
    CHECK(metrics.p95_latency_us == 2250000 && metrics.p99_latency_us == 2250000 && metrics.p999_latency_us == 2250000);
    statistics.count = 5; /* Previously qsort could cross the allocation bound. */
    CHECK(!dp_statistics_percentile(&statistics, 500, &tick));
    CHECK(dp_statistics_record(&statistics, 1, 1) == DP_STATISTICS_INVALID);
    statistics.count = 4;
    dp_statistics_destroy(&statistics);
    phase.stop = DP_STOP_DURATION;
    CHECK(dp_measurement_status(&phase) == DP_RUN_ERROR);
    phase.has_metrics = true; phase.metrics = metrics;
    CHECK(dp_measurement_status(&phase) == DP_RUN_COMPLETE);
    report.result_count = 1;
    report.results[0].status = DP_RUN_LIMITED_BUDGET;
    report.results[0].measurement = phase;
    report.exit_code = DP_EXIT_OK;
    CHECK(dp_suite_finalize(&report) == DP_EXIT_OK && !report.complete);
    CHECK(strcmp(dp_suite_outcome(&report), "incomplete") == 0);
    report.config.require_complete = true;
    CHECK(dp_suite_finalize(&report) == DP_EXIT_INCOMPLETE);
    report.exit_code = DP_EXIT_CANCELLED;
    CHECK(dp_suite_finalize(&report) == DP_EXIT_CANCELLED && strcmp(dp_suite_outcome(&report), "cancelled") == 0);
    report.result_count = DP_MAX_RESULTS + 1;
    CHECK(!dp_suite_aggregate(&report));
    memset(&report, 0, sizeof(report));
    report.result_count = 2;
    for (size_t index = 0; index < 2; ++index) {
        report.results[index].status = DP_RUN_COMPLETE;
        report.results[index].measurement = phase;
        report.results[index].measurement.metrics.total_bytes = UINT64_MAX;
    }
    CHECK(!dp_suite_aggregate(&report) && !report.complete);
    CHECK(dp_suite_execute(NULL, NULL, NULL, NULL) == DP_EXIT_ARGUMENT);
    for (size_t index = 0; index < 259; ++index) { long_path[index] = L'a'; }
    long_path[0] = L'E'; long_path[1] = L':'; long_path[2] = L'\\'; long_path[259] = L'\0';
    CHECK(!dp_directory_syntax(long_path, L'E'));
    CHECK(dp_directory_syntax(L"E:\\\u6e2c\u8a66", L'E'));
    CHECK(CreatePipe(&input, &output, NULL, 0));
    descriptor = _open_osfhandle((intptr_t)output, _O_WRONLY | _O_BINARY);
    CHECK(descriptor >= 0);
    stream = _fdopen(descriptor, "wb"); CHECK(stream != NULL);
    CHECK(dp_fprint_path(stream, "Path: ", L"E:\\\u6e2c\u8a66"));
    CHECK(ReadFile(input, encoded, sizeof(encoded) - 1, &received, NULL));
    CHECK(strcmp(encoded, "Path: E:\\\xe6\xb8\xac\xe8\xa9\xa6\n") == 0);
    CHECK(CloseHandle(input));
    memset(&report, 0, sizeof(report));
    CHECK(!dp_report_print(&report, stream)); /* Detect buffered broken-pipe flush. */
    (void)fclose(stream);
    return EXIT_SUCCESS;
}
