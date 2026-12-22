#include "benchmark.h"
#include "test.h"

#include <inttypes.h>
#include <string.h>

static uint64_t total_written;

#define REQUIRE(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "%s:%d: %s; %s\n", __FILE__, __LINE__, #condition, error); \
        success = false; goto cleanup; \
    } \
} while (0)

static bool file_removed(const wchar_t *path)
{
    DWORD attributes = GetFileAttributesW(path);
    return attributes == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND;
}

static bool read_and_short_io(const dp_config *config)
{
    dp_io_session session = {0};
    dp_cancel cancel = {0};
    dp_phase_result warmup, sequential, random, incomplete;
    char error[256] = {0};
    bool success = true;
    unsigned char expected[4096];
    uint64_t state = UINT64_C(0xd15c202600000001);
    uint64_t offset;
    LARGE_INTEGER position;
    LARGE_INTEGER wall_start, wall_end;
    HANDLE collision;
    REQUIRE(dp_io_open(&session, config, &cancel, error, sizeof(error)));
    REQUIRE(dp_io_prepare(&session, error, sizeof(error)));
    REQUIRE(session.writes.completed == DP_MIB && session.writes.reserved == DP_MIB);
    /* Validate every initialized byte using a freshly generated reference. */
    position.QuadPart = 0;
    REQUIRE(SetFilePointerEx(session.file, position, NULL, FILE_BEGIN));
    for (offset = 0; offset < DP_MIB; offset += 4096) {
        DWORD completed;
        dp_fill_data(expected, sizeof(expected), &state);
        REQUIRE(ReadFile(session.file, session.buffer, 4096, &completed, NULL));
        REQUIRE(completed == 4096 && memcmp(session.buffer, expected, sizeof(expected)) == 0);
    }
    collision = CreateFileW(session.path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (collision != INVALID_HANDLE_VALUE) {
        (void)CloseHandle(collision);
        REQUIRE(false);
    }
    REQUIRE(QueryPerformanceCounter(&wall_start));
    REQUIRE(dp_io_phase(&session, false, 1, false, &warmup, error, sizeof(error)));
    REQUIRE(!warmup.has_metrics && warmup.stop == DP_STOP_DURATION);
    REQUIRE(dp_io_phase(&session, false, 1, true, &sequential, error, sizeof(error)));
    REQUIRE(QueryPerformanceCounter(&wall_end));
    REQUIRE(sequential.has_metrics && sequential.stop == DP_STOP_DURATION);
    REQUIRE(sequential.metrics.elapsed_seconds >= 1.0 && sequential.metrics.elapsed_seconds < 3.0);
    REQUIRE((double)(wall_end.QuadPart - wall_start.QuadPart) / (double)session.qpc_frequency >=
        sequential.metrics.elapsed_seconds + 0.95);
    REQUIRE(sequential.metrics.total_bytes == sequential.metrics.completed_operations * 4096);
    REQUIRE(sequential.metrics.mean_latency_us >= sequential.metrics.min_latency_us);
    REQUIRE(sequential.metrics.min_latency_us <= sequential.metrics.p50_latency_us);
    REQUIRE(sequential.metrics.p50_latency_us <= sequential.metrics.p95_latency_us);
    REQUIRE(sequential.metrics.p95_latency_us <= sequential.metrics.p99_latency_us);
    REQUIRE(sequential.metrics.p99_latency_us <= sequential.metrics.p999_latency_us);
    REQUIRE(sequential.metrics.p999_latency_us <= sequential.metrics.max_latency_us);
    session.pattern = DP_ACCESS_RANDOM;
    REQUIRE(dp_io_phase(&session, false, 1, true, &random, error, sizeof(error)));
    REQUIRE(random.has_metrics && random.stop == DP_STOP_DURATION);
    REQUIRE(session.writes.completed == DP_MIB); /* Reads/warm-up did not write. */
    /* Force a real EOF/short read on this owned file, never on a user's file. */
    position.QuadPart = 0;
    REQUIRE(SetFilePointerEx(session.file, position, NULL, FILE_BEGIN));
    REQUIRE(SetEndOfFile(session.file));
    REQUIRE(!dp_io_phase(&session, false, 1, true, &incomplete, error, sizeof(error)));
    REQUIRE(incomplete.stop == DP_STOP_ERROR && !incomplete.has_metrics);
    REQUIRE(strstr(error, "Incomplete I/O") != NULL || strstr(error, "I/O failed") != NULL);
cleanup:
    total_written += session.writes.completed;
    if (!dp_io_close(&session, error, sizeof(error))) {
        success = false;
    }
    if (session.path[0] != L'\0' && !file_removed(session.path)) {
        success = false;
    }
    return success;
}

static bool budget_test(const dp_config *base, bool warmup)
{
    dp_config config = *base;
    dp_io_session session = {0};
    dp_cancel cancel = {0};
    dp_phase_result result;
    char error[256] = {0};
    bool success = true;
    config.write_budget += warmup ? 8192 : 12288;
    config.run_write = true;
    config.run_read = false;
    config.write_through = true;
    config.profile_index = warmup ? 1 : 3;
    config.pattern = warmup ? DP_ACCESS_SEQUENTIAL : DP_ACCESS_RANDOM;
    REQUIRE(dp_io_open(&session, &config, &cancel, error, sizeof(error)));
    REQUIRE(dp_io_prepare(&session, error, sizeof(error)));
    if (warmup) {
        REQUIRE(dp_io_phase(&session, true, 1, false, &result, error, sizeof(error)));
        REQUIRE(result.stop == DP_STOP_BUDGET && !result.has_metrics);
        REQUIRE(session.writes.warmup == 8192 && session.writes.measurement == 0);
    }
    REQUIRE(dp_io_phase(&session, true, 1, true, &result, error, sizeof(error)));
    REQUIRE(result.stop == DP_STOP_BUDGET);
    if (warmup) {
        REQUIRE(!result.has_metrics);
    } else {
        REQUIRE(result.has_metrics && result.metrics.completed_operations == 3);
        REQUIRE(result.metrics.total_bytes == 12288 && session.writes.measurement == 12288);
        REQUIRE(result.metrics.elapsed_seconds > 0 && result.metrics.elapsed_seconds < 1);
    }
    REQUIRE(session.writes.completed == config.write_budget && session.writes.reserved == config.write_budget);
    REQUIRE(session.writes.preparation == DP_MIB);
cleanup:
    total_written += session.writes.completed;
    if (!dp_io_close(&session, error, sizeof(error))) {
        success = false;
    }
    if (session.path[0] != L'\0' && !file_removed(session.path)) {
        success = false;
    }
    return success;
}

typedef struct cancel_context {
    const dp_config *config;
    HANDLE ready;
    dp_cancel cancel;
    bool success;
    uint64_t written;
} cancel_context;

static DWORD WINAPI cancel_worker(void *argument)
{
    cancel_context *context = argument;
    dp_io_session session = {0};
    dp_phase_result result;
    char error[256] = {0};
    bool success = true;
    REQUIRE(dp_io_open(&session, context->config, &context->cancel, error, sizeof(error)));
    REQUIRE(dp_io_prepare(&session, error, sizeof(error)));
    REQUIRE(SetEvent(context->ready));
    REQUIRE(dp_io_phase(&session, false, 10, true, &result, error, sizeof(error)));
    REQUIRE(result.stop == DP_STOP_CANCELLED);
cleanup:
    context->written = session.writes.completed;
    if (!dp_io_close(&session, error, sizeof(error))) {
        success = false;
    }
    if (session.path[0] != L'\0' && !file_removed(session.path)) {
        success = false;
    }
    context->success = success;
    (void)SetEvent(context->ready);
    return 0;
}

static bool cancellation_test(const dp_config *config)
{
    dp_io_session session = {0};
    dp_cancel cancel = {0};
    cancel_context context = {0};
    char error[256] = {0};
    bool success = true;
    HANDLE worker = NULL;
    DWORD ready_result;
    /* Cancel before creation, and after open but before any preparation write. */
    dp_cancel_request(&cancel);
    REQUIRE(!dp_io_open(&session, config, &cancel, error, sizeof(error)));
    REQUIRE(session.file == INVALID_HANDLE_VALUE && session.writes.completed == 0);
    REQUIRE(dp_io_close(&session, error, sizeof(error)));
    cancel.requested = 0;
    REQUIRE(dp_io_open(&session, config, &cancel, error, sizeof(error)));
    dp_cancel_request(&cancel);
    REQUIRE(!dp_io_prepare(&session, error, sizeof(error)) && session.writes.completed == 0);
    REQUIRE(dp_io_close(&session, error, sizeof(error)));
    REQUIRE(file_removed(session.path));
    context.config = config;
    context.ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    REQUIRE(context.ready != NULL);
    worker = CreateThread(NULL, 0, cancel_worker, &context, 0, NULL);
    REQUIRE(worker != NULL);
    ready_result = WaitForSingleObject(context.ready, 5000);
    if (ready_result == WAIT_OBJECT_0) {
        Sleep(50);
    }
    dp_cancel_request(&context.cancel);
    while (WaitForSingleObject(worker, 10) != WAIT_OBJECT_0) {
        (void)CancelSynchronousIo(worker);
    }
    total_written += context.written;
    REQUIRE(ready_result == WAIT_OBJECT_0 && context.success && context.written == DP_MIB);
cleanup:
    if (worker != NULL) {
        dp_cancel_request(&context.cancel);
        while (WaitForSingleObject(worker, 10) != WAIT_OBJECT_0) {
            (void)CancelSynchronousIo(worker);
        }
        (void)CloseHandle(worker);
    }
    if (context.ready != NULL) {
        (void)CloseHandle(context.ready);
    }
    if (!dp_io_close(&session, error, sizeof(error))) {
        success = false;
    }
    return success;
}

int main(void)
{
    dp_config config;
    wchar_t directory[260];
    DWORD length = GetCurrentDirectoryW(260, directory);
    bool success;
    CHECK(length >= 3 && length < 260);
    dp_config_defaults(&config);
    config.drive = directory[0];
    (void)swprintf(config.directory, 260, L"%ls", directory);
    config.file_size = DP_MIB;
    config.block_size = 4096;
    config.write_budget = DP_MIB;
    config.run_write = false;
    config.confirm_writes = true;
    config.synchronous = true;
    success = read_and_short_io(&config);
    if (success) { success = budget_test(&config, false); }
    if (success) { success = budget_test(&config, true); }
    if (success) { success = cancellation_test(&config); }
    (void)printf("INTEGRATION_BYTES_WRITTEN=%" PRIu64 "\n", total_written);
    CHECK(success);
    CHECK(total_written == UINT64_C(4214784));
    return EXIT_SUCCESS;
}
