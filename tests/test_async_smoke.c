#include "benchmark.h"
#include "test.h"

#include <inttypes.h>
#include <math.h>
#include <float.h>
#include <string.h>

static uint64_t written;

#define REQUIRE(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "%s:%d: %s; %s\n", __FILE__, __LINE__, #condition, error); \
        success = false; goto cleanup; \
    } \
} while (0)

static bool metrics_valid(const dp_metrics *metrics, uint64_t block)
{
    return metrics->completed_operations != 0 && metrics->total_bytes == metrics->completed_operations * block &&
        metrics->elapsed_seconds > 0 && metrics->iops <= DBL_MAX && metrics->iops > 0 &&
        fabs(metrics->iops * metrics->elapsed_seconds - (double)metrics->completed_operations) < 0.01 &&
        metrics->min_latency_us <= metrics->mean_latency_us && metrics->mean_latency_us <= metrics->max_latency_us &&
        metrics->p50_latency_us <= metrics->p95_latency_us && metrics->p95_latency_us <= metrics->p99_latency_us &&
        metrics->p99_latency_us <= metrics->p999_latency_us && metrics->p999_latency_us <= metrics->max_latency_us;
}

static bool finish(dp_io_session *session, bool success, char *error, size_t size)
{
    written += session->writes.completed;
    if (!dp_io_close(session, error, size) || (session->created && !session->cleanup_verified)) {
        (void)fprintf(stderr, "Cleanup failed: %s\n", error);
        return false;
    }
    return success;
}

static bool reference_test(const dp_config *base, dp_metrics *metrics)
{
    dp_config config = *base;
    dp_io_session session = {0};
    dp_cancel cancel = {0};
    dp_phase_result result;
    char error[256] = {0};
    bool success = true;
    config.synchronous = true;
    REQUIRE(dp_io_open(&session, &config, &cancel, error, sizeof(error)));
    REQUIRE(!session.asynchronous);
    REQUIRE(dp_io_prepare(&session, error, sizeof(error)));
    REQUIRE(dp_io_phase(&session, false, 1, true, &result, error, sizeof(error)));
    REQUIRE(result.has_metrics && metrics_valid(&result.metrics, config.block_size));
    *metrics = result.metrics;
cleanup:
    return finish(&session, success, error, sizeof(error));
}

static bool queue_tests(const dp_config *config, const dp_metrics *reference)
{
    const uint32_t depths[] = {1, 2, 4, 8, 16, 32};
    dp_io_session session = {0};
    dp_cancel cancel = {0};
    dp_phase_result result, warmup;
    LARGE_INTEGER start, end, file_end;
    char error[256] = {0};
    bool success = true;
    size_t index;
    REQUIRE(dp_io_open(&session, config, &cancel, error, sizeof(error)));
    REQUIRE(session.asynchronous);
    REQUIRE(dp_io_prepare(&session, error, sizeof(error)));
    REQUIRE(QueryPerformanceCounter(&start));
    REQUIRE(dp_io_async_phase(&session, false, 1, false, &warmup, error, sizeof(error)));
    REQUIRE(!warmup.has_metrics && warmup.submitted != 0 && warmup.drained && session.outstanding == 0);
    REQUIRE(warmup.submitted == warmup.completion_packets);
    for (index = 0; index < sizeof(depths) / sizeof(depths[0]); ++index) {
        session.queue_depth = depths[index];
        REQUIRE(dp_io_async_phase(&session, false, 1, true, &result, error, sizeof(error)));
        REQUIRE(result.stop == DP_STOP_DURATION && result.drained && result.has_metrics);
        REQUIRE(session.outstanding == 0 && result.submitted == result.completion_packets);
        REQUIRE(result.submitted == result.immediate_successes + result.pending_returns);
        REQUIRE(result.metrics.completed_operations == result.completion_packets);
        REQUIRE(result.peak_outstanding == depths[index]);
        REQUIRE(result.failed_completions == 0 && result.rejected_submissions == 0);
        if (depths[index] == 32) { REQUIRE(result.late_completions != 0); }
        REQUIRE(result.metrics.elapsed_seconds >= 1 && result.metrics.elapsed_seconds < 3);
        REQUIRE(metrics_valid(&result.metrics, config->block_size));
        if (index == 0) {
            REQUIRE(QueryPerformanceCounter(&end));
            REQUIRE((double)(end.QuadPart - start.QuadPart) / (double)session.qpc_frequency >=
                result.metrics.elapsed_seconds + 0.95);
            /* Compare validity and accounting, never require equal performance. */
            REQUIRE(fabs(reference->elapsed_seconds - result.metrics.elapsed_seconds) < 1.0);
            (void)printf("QD1 comparison: sync %.3f MB/s, %.3f IOPS; IOCP %.3f MB/s, %.3f IOPS\n",
                reference->megabytes_per_second, reference->iops,
                result.metrics.megabytes_per_second, result.metrics.iops);
        }
        (void)printf("QD%u: submitted=%" PRIu64 ", packets=%" PRIu64 ", peak=%" PRIu64 ", drained=yes\n",
            depths[index], result.submitted, result.completion_packets, result.peak_outstanding);
    }
    REQUIRE(session.writes.completed == DP_MIB);
    /* A real short asynchronous read on the owned file. This cannot touch a
     * user's file. The retained logical test size lets the engine observe EOF. */
    file_end.QuadPart = 512;
    REQUIRE(SetFilePointerEx(session.file, file_end, NULL, FILE_BEGIN));
    REQUIRE(SetEndOfFile(session.file));
    session.queue_depth = 1;
    session.pattern = DP_ACCESS_SEQUENTIAL;
    REQUIRE(!dp_io_async_phase(&session, false, 1, true, &result, error, sizeof(error)));
    REQUIRE(result.stop == DP_STOP_ERROR && result.drained && !result.has_metrics);
    REQUIRE(result.partial_completions == 1 && result.failed_completions == 1);
    REQUIRE(result.submitted == result.completion_packets && session.outstanding == 0);
    file_end.QuadPart = 0;
    REQUIRE(SetFilePointerEx(session.file, file_end, NULL, FILE_BEGIN));
    REQUIRE(SetEndOfFile(session.file));
    session.queue_depth = 8;
    REQUIRE(!dp_io_async_phase(&session, false, 1, true, &result, error, sizeof(error)));
    REQUIRE(result.stop == DP_STOP_ERROR && result.drained && session.outstanding == 0);
    REQUIRE(result.submitted == result.completion_packets);
    REQUIRE(result.rejected_submissions + result.failed_completions > 0);
cleanup:
    return finish(&session, success, error, sizeof(error));
}

static bool sequential_profile_test(const dp_config *base)
{
    dp_config config = *base;
    dp_io_session session = {0};
    dp_cancel cancel = {0};
    dp_phase_result result;
    char error[256] = {0};
    bool success = true;
    config.profile_index = 0;
    config.pattern = DP_ACCESS_SEQUENTIAL;
    config.block_size = DP_MIB;
    config.queue_depth = 8;
    REQUIRE(dp_io_open(&session, &config, &cancel, error, sizeof(error)));
    REQUIRE(dp_io_prepare(&session, error, sizeof(error)));
    REQUIRE(dp_io_async_phase(&session, false, 1, true, &result, error, sizeof(error)));
    REQUIRE(result.drained && result.has_metrics && metrics_valid(&result.metrics, DP_MIB));
    REQUIRE(result.peak_outstanding == 8 && result.submitted == result.completion_packets);
cleanup:
    return finish(&session, success, error, sizeof(error));
}

static bool budget_test(const dp_config *base, bool warmup)
{
    dp_config config = *base;
    dp_io_session session = {0};
    dp_cancel cancel = {0};
    dp_phase_result result;
    char error[256] = {0};
    bool success = true;
    uint64_t blocks = warmup ? 7 : 17;
    config.queue_depth = 32;
    config.write_budget = DP_MIB + blocks * 4096;
    config.run_read = false;
    config.run_write = true;
    config.write_through = true;
    REQUIRE(dp_io_open(&session, &config, &cancel, error, sizeof(error)));
    REQUIRE(dp_io_prepare(&session, error, sizeof(error)));
    REQUIRE(dp_io_async_phase(&session, true, 1, !warmup, &result, error, sizeof(error)));
    REQUIRE(result.stop == DP_STOP_BUDGET && result.drained);
    REQUIRE(result.submitted == blocks && result.completion_packets == blocks);
    REQUIRE(result.peak_outstanding == blocks && session.outstanding == 0);
    REQUIRE(session.writes.completed == config.write_budget && session.writes.reserved == config.write_budget);
    if (warmup) {
        REQUIRE(!result.has_metrics && session.writes.warmup == blocks * 4096);
        REQUIRE(dp_io_async_phase(&session, true, 1, true, &result, error, sizeof(error)));
        REQUIRE(result.drained && !result.has_metrics && result.stop == DP_STOP_BUDGET);
        REQUIRE(result.submitted == 0 && session.writes.measurement == 0);
    } else {
        REQUIRE(result.has_metrics && result.metrics.completed_operations == blocks);
        REQUIRE(result.metrics.total_bytes == blocks * 4096 && session.writes.measurement == blocks * 4096);
    }
cleanup:
    return finish(&session, success, error, sizeof(error));
}

int main(void)
{
    dp_config config;
    dp_metrics reference = {0};
    wchar_t directory[260];
    bool success;
    DWORD length = GetCurrentDirectoryW(260, directory);
    CHECK(length >= 3 && length < 260);
    dp_config_defaults(&config);
    config.drive = directory[0];
    (void)swprintf(config.directory, 260, L"%ls", directory);
    config.file_size = DP_MIB;
    config.block_size = 4096;
    config.profile_index = 3;
    config.pattern = DP_ACCESS_RANDOM;
    config.write_budget = DP_MIB;
    config.run_write = false;
    config.confirm_writes = true;
    success = reference_test(&config, &reference);
    if (success) { success = queue_tests(&config, &reference); }
    if (success) { success = sequential_profile_test(&config); }
    if (success) { success = budget_test(&config, false); }
    if (success) { success = budget_test(&config, true); }
    (void)printf("ASYNC_TEST_BYTES_WRITTEN=%" PRIu64 "\n", written);
    CHECK(success && written == UINT64_C(5341184));
    return EXIT_SUCCESS;
}
