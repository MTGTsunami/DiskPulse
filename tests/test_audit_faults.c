/* Compile the actual scheduler with deterministic Win32 boundary substitutes.
 * This test performs no file I/O. It tests production control flow, not a second
 * implementation of the scheduler. Test substitutes never enter diskpulse.exe. */
#include "benchmark.h"
#include "utils.h"
#include "test.h"
#include <math.h>
#include <string.h>

typedef enum scenario {
    NORMAL, REVERSE, SUBMIT_FAIL, PARTIAL, DEVICE_REMOVED, PORT_FAIL,
    CANCEL_RACE, CANCEL_ABORT, QUARANTINE, META_FAIL, BUFFER_FAIL, STATS_FAIL, DEADLINE
} scenario;
typedef struct fake_request { OVERLAPPED *request; DWORD bytes, error; bool live; } fake_request;
static struct {
    scenario mode;
    fake_request queue[8];
    unsigned int accepted, calls, dequeued, cancel_calls;
    uint64_t ticks;
    dp_cancel *cancel;
    void *allocation, *requests;
    bool freed_live;
} fake;

static BOOL fake_counter(LARGE_INTEGER *counter)
{
    counter->QuadPart = (LONGLONG)++fake.ticks;
    return TRUE;
}
static bool fake_validate(dp_io_session *session, char *error, size_t size)
{
    (void)error; (void)size;
    return session->prepared;
}
static HANDLE fake_port(HANDLE file, HANDLE port, ULONG_PTR key, DWORD concurrency)
{
    (void)file; (void)port; (void)key; (void)concurrency;
    return (HANDLE)(uintptr_t)2;
}
static BOOL fake_issue(HANDLE file, const void *buffer, DWORD bytes, DWORD *done, OVERLAPPED *request)
{
    unsigned int slot = fake.accepted;
    (void)file; (void)buffer; (void)done;
    ++fake.calls;
    if (fake.mode == SUBMIT_FAIL && fake.calls == 2) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    if (slot >= 8) { SetLastError(ERROR_INVALID_DATA); return FALSE; }
    fake.queue[slot] = (fake_request){request, bytes, ERROR_SUCCESS, true};
    if (fake.mode == PARTIAL && slot == 0) { fake.queue[slot].bytes = 512; }
    if (fake.mode == DEVICE_REMOVED && slot == 0) { fake.queue[slot].error = ERROR_DEVICE_NOT_CONNECTED; fake.queue[slot].bytes = 0; }
    ++fake.accepted;
    if ((slot % 2) == 0) { return TRUE; }
    SetLastError(ERROR_IO_PENDING);
    return FALSE;
}
static BOOL fake_cancel(HANDLE file, OVERLAPPED *request)
{
    (void)file; (void)request;
    ++fake.cancel_calls;
    if (fake.mode == CANCEL_RACE) { SetLastError(ERROR_NOT_FOUND); return FALSE; }
    for (unsigned int index = 0; index < fake.accepted; ++index) {
        if (fake.queue[index].live) { fake.queue[index].error = ERROR_OPERATION_ABORTED; fake.queue[index].bytes = 0; }
    }
    return TRUE;
}
static BOOL fake_dequeue(HANDLE port, DWORD *bytes, ULONG_PTR *key, OVERLAPPED **request, DWORD timeout)
{
    unsigned int selected = 8;
    (void)port; (void)timeout;
    *request = NULL;
    if (fake.mode == PORT_FAIL || fake.mode == QUARANTINE) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    if ((fake.mode == CANCEL_ABORT || fake.mode == CANCEL_RACE) && fake.cancel_calls == 0) {
        dp_cancel_request(fake.cancel);
        SetLastError(WAIT_TIMEOUT);
        return FALSE;
    }
    for (unsigned int index = 0; index < fake.accepted; ++index) {
        if (fake.queue[index].live) { selected = index; if (fake.mode != REVERSE) { break; } }
    }
    if (selected == 8) { SetLastError(ERROR_INVALID_DATA); return FALSE; }
    fake_request *item = &fake.queue[selected];
    *request = item->request; *bytes = item->bytes; *key = 1;
    item->live = false; ++fake.dequeued;
    SetLastError(item->error);
    return item->error == ERROR_SUCCESS;
}
static BOOL fake_result(HANDLE file, OVERLAPPED *request, DWORD *bytes, BOOL wait)
{
    (void)file; (void)wait;
    if (fake.mode == QUARANTINE) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    for (unsigned int index = 0; index < fake.accepted; ++index) {
        if (fake.queue[index].request == request && fake.queue[index].live) {
            fake.queue[index].live = false;
            *bytes = fake.queue[index].bytes;
            SetLastError(fake.queue[index].error);
            return fake.queue[index].error == ERROR_SUCCESS;
        }
    }
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}
static bool any_live(void)
{
    for (unsigned int index = 0; index < fake.accepted; ++index) { if (fake.queue[index].live) { return true; } }
    return false;
}
static void *fake_calloc(size_t count, size_t size)
{
    if (fake.mode == META_FAIL) { return NULL; }
    fake.requests = calloc(count, size);
    return fake.requests;
}
static void fake_free(void *memory)
{
    if (memory == fake.requests && any_live()) { fake.freed_live = true; return; }
    free(memory);
    if (memory == fake.requests) { fake.requests = NULL; }
}
static LPVOID fake_allocate(LPVOID address, SIZE_T size, DWORD type, DWORD protect)
{
    if (fake.mode == BUFFER_FAIL) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    fake.allocation = VirtualAlloc(address, size, type, protect);
    return fake.allocation;
}
static BOOL fake_release(LPVOID memory, SIZE_T size, DWORD type)
{
    if (any_live()) { fake.freed_live = true; return FALSE; }
    BOOL result = VirtualFree(memory, size, type);
    if (result) { fake.allocation = NULL; }
    return result;
}
static bool fake_statistics(dp_statistics *statistics, size_t count)
{
    return fake.mode != STATS_FAIL && dp_statistics_init(statistics, count);
}
static BOOL fake_close(HANDLE handle) { (void)handle; return TRUE; }
static BOOL fake_flush(HANDLE handle) { (void)handle; return TRUE; }

#define QueryPerformanceCounter fake_counter
#define dp_io_validate_phase fake_validate
#define CreateIoCompletionPort fake_port
#define WriteFile fake_issue
#define ReadFile fake_issue
#define GetQueuedCompletionStatus fake_dequeue
#define GetOverlappedResult fake_result
#define CancelIoEx fake_cancel
#define VirtualAlloc fake_allocate
#define VirtualFree fake_release
#define CloseHandle fake_close
#define FlushFileBuffers fake_flush
#define calloc fake_calloc
#define free fake_free
#define dp_statistics_init fake_statistics
#include "../src/io_async.c"
#undef free
#undef calloc
#undef VirtualFree

static int exercise(scenario mode)
{
    dp_io_session session = {0};
    dp_cancel cancel = {0};
    dp_phase_result result;
    char error[256] = {0};
    bool ok;
    memset(&fake, 0, sizeof(fake)); fake.mode = mode; fake.cancel = &cancel;
    session.file = (HANDLE)(uintptr_t)1;
    session.cancel = &cancel;
    session.prepared = true; session.asynchronous = true;
    session.file_size = 8192; session.block_size = 4096;
    session.queue_depth = 2; session.threads = 1;
    session.qpc_frequency = mode == DEADLINE ? 10 : 1000;
    session.alignment = (dp_alignment){512, 4096, 4096, 4096};
    session.writes.limit = 8192;
    ok = dp_io_async_phase(&session, mode != DEADLINE, 1, true, &result, error, sizeof(error));
    CHECK(!fake.freed_live);
    CHECK(session.writes.reserved <= session.writes.limit && session.writes.completed <= session.writes.reserved);
    if (mode == QUARANTINE) {
        CHECK(!ok && !result.drained && session.outstanding == 2 && session.poisoned);
        CHECK(fake.allocation != NULL && fake.requests != NULL);
        /* No real I/O exists: clear the fake liveness and reclaim the intentional
         * quarantine so the test process itself remains leak free. */
        for (unsigned int index = 0; index < fake.accepted; ++index) { fake.queue[index].live = false; }
        CHECK(VirtualFree(fake.allocation, 0, MEM_RELEASE)); free(fake.requests);
        return EXIT_SUCCESS;
    }
    CHECK(result.drained && session.outstanding == 0 && !any_live());
    CHECK(fake.allocation == NULL && fake.requests == NULL);
    CHECK(result.submitted == result.completion_packets + result.fallback_completions);
    if (mode == NORMAL || mode == REVERSE) {
        CHECK(ok && result.stop == DP_STOP_BUDGET && result.metrics.completed_operations == 2);
        CHECK(result.immediate_successes == 1 && result.pending_returns == 1 && result.peak_outstanding == 2);
        CHECK(session.writes.completed == 8192 && session.writes.reserved == 8192);
        if (mode == NORMAL) {
            CHECK(fabs(result.metrics.elapsed_seconds - 0.007) < 1e-12);
            CHECK(result.metrics.mean_latency_us == 3500 && result.metrics.p50_latency_us == 3000);
            CHECK(result.metrics.p99_latency_us == 4000 && fabs(result.metrics.iops - 2000.0 / 7.0) < 1e-9);
        }
    } else if (mode == DEADLINE) {
        CHECK(ok && result.stop == DP_STOP_DURATION && result.metrics.completed_operations == 3);
        CHECK(result.late_completions == 2 && fabs(result.metrics.elapsed_seconds - 1.2) < 1e-12);
    } else if (mode == CANCEL_RACE || mode == CANCEL_ABORT) {
        CHECK(ok && result.stop == DP_STOP_CANCELLED && fake.cancel_calls > 0);
        CHECK(result.cancelled_operations == (mode == CANCEL_ABORT ? 2U : 0U));
    } else {
        CHECK(!ok && result.stop == DP_STOP_ERROR);
        if (mode == PORT_FAIL) { CHECK(result.fallback_completions == 2 && result.completion_packets == 0 && session.poisoned); }
        if (mode == PARTIAL) { CHECK(result.partial_completions == 1 && session.writes.completed == 512); }
        if (mode == SUBMIT_FAIL) { CHECK(result.rejected_submissions == 1 && session.writes.reserved == 8192); }
        if (mode == META_FAIL || mode == BUFFER_FAIL || mode == STATS_FAIL) { CHECK(result.submitted == 0); }
    }
    return EXIT_SUCCESS;
}

int main(void)
{
    for (int mode = NORMAL; mode <= DEADLINE; ++mode) { CHECK(exercise((scenario)mode) == EXIT_SUCCESS); }
    (void)puts("FAULT_TEST_BYTES_WRITTEN=0 (all I/O simulated)");
    return EXIT_SUCCESS;
}
