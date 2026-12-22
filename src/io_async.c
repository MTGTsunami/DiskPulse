#include "benchmark.h"
#include "utils.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct async_request {
    OVERLAPPED overlapped; /* First member: completion packet identifies this slot. */
    unsigned char *buffer;
    uint64_t started;
    dp_request_state state;
} async_request;

typedef struct async_phase {
    dp_io_session *session;
    dp_phase_result *result;
    async_request *requests;
    dp_statistics statistics;
    dp_offsets offsets;
    uint64_t start;
    uint64_t duration;
    uint64_t end;
    bool write;
    bool measure;
    bool stopped;
    DWORD failure;
    const char *failure_operation;
} async_phase;

bool dp_async_expects_packet(bool immediate_success, DWORD error)
{
    /* We never enable FILE_SKIP_COMPLETION_PORT_ON_SUCCESS. Immediate success
     * therefore still owns its slot until an IOCP packet has been dequeued. */
    return immediate_success || error == ERROR_IO_PENDING;
}

bool dp_async_sample_room(size_t completed, uint64_t outstanding, size_t capacity)
{
    return completed < capacity && outstanding < (uint64_t)(capacity - completed);
}

dp_issue_result dp_async_issue_transition(dp_request_state *state, bool immediate, DWORD error)
{
    if (state == NULL || *state != DP_REQUEST_IDLE) { return DP_ISSUE_INVALID; }
    if (!dp_async_expects_packet(immediate, error)) { return DP_ISSUE_REJECTED; }
    *state = DP_REQUEST_WAITING;
    return DP_ISSUE_ACCEPTED;
}

bool dp_async_completion_transition(dp_request_state *state)
{
    if (state == NULL || *state != DP_REQUEST_WAITING) { return false; }
    *state = DP_REQUEST_IDLE;
    return true;
}

static bool now_ticks(uint64_t *ticks)
{
    LARGE_INTEGER now;
    if (!QueryPerformanceCounter(&now) || now.QuadPart < 0) { return false; }
    *ticks = (uint64_t)now.QuadPart;
    return true;
}

/* One owner performs submission, completion accounting, and budget reservation.
 * Even immediate completions cannot be dequeued before the submission returns. */
static void fail_phase(async_phase *phase, const char *operation, DWORD code)
{
    if (phase->failure == ERROR_SUCCESS) {
        phase->failure = code == ERROR_SUCCESS ? ERROR_INVALID_DATA : code;
        phase->failure_operation = operation;
    }
    phase->stopped = true;
    phase->result->stop = DP_STOP_ERROR;
    (void)CancelIoEx(phase->session->file, NULL);
}

static bool stop_submissions(async_phase *phase)
{
    uint64_t now;
    if (dp_cancelled(phase->session->cancel)) {
        phase->stopped = true;
        if (phase->failure == ERROR_SUCCESS) { phase->result->stop = DP_STOP_CANCELLED; }
        (void)CancelIoEx(phase->session->file, NULL);
    }
    if (phase->stopped) { return true; }
    if (!now_ticks(&now) || now < phase->start) {
        fail_phase(phase, "Invalid QPC interval", ERROR_INVALID_DATA);
        return true;
    }
    if (now > phase->end) { phase->end = now; }
    if (now - phase->start >= phase->duration) {
        phase->stopped = true;
        phase->result->stop = DP_STOP_DURATION;
    } else if (phase->measure && !dp_async_sample_room(phase->statistics.count,
               phase->session->outstanding, phase->statistics.capacity)) {
        phase->stopped = true;
        phase->result->stop = DP_STOP_SAMPLES;
    } else if (phase->write && phase->session->block_size >
               phase->session->writes.limit - phase->session->writes.reserved) {
        phase->stopped = true;
        phase->result->stop = DP_STOP_BUDGET;
    }
    return phase->stopped;
}

static void submit(async_phase *phase, async_request *request)
{
    dp_io_session *session = phase->session;
    uint64_t offset;
    BOOL immediate;
    DWORD code;
    if (stop_submissions(phase)) { return; }
    if (request->state != DP_REQUEST_IDLE || !dp_offsets_next(&phase->offsets, &offset) ||
        !dp_io_request_valid(&session->alignment, (uintptr_t)request->buffer, offset,
                              session->block_size, session->file_size)) {
        fail_phase(phase, "Invalid asynchronous request state", ERROR_INVALID_PARAMETER);
        return;
    }
    if (phase->write && !dp_write_reserve(&session->writes, session->block_size)) {
        fail_phase(phase, "Write reservation invariant failed", ERROR_DISK_FULL);
        return;
    }
    memset(&request->overlapped, 0, sizeof(request->overlapped));
    request->overlapped.Offset = (DWORD)offset;
    request->overlapped.OffsetHigh = (DWORD)(offset >> 32);
    if (!now_ticks(&request->started)) {
        fail_phase(phase, "Cannot time request submission", ERROR_INVALID_DATA);
        return;
    }
    if (phase->write) {
        immediate = WriteFile(session->file, request->buffer, (DWORD)session->block_size, NULL, &request->overlapped);
    } else {
        immediate = ReadFile(session->file, request->buffer, (DWORD)session->block_size, NULL, &request->overlapped);
    }
    code = immediate ? ERROR_SUCCESS : GetLastError();
    if (dp_async_issue_transition(&request->state, immediate != FALSE, code) != DP_ISSUE_ACCEPTED) {
        /* Immediate failure has no packet. Other slots still must be drained. */
        ++phase->result->rejected_submissions;
        fail_phase(phase, "Asynchronous submission failed", code);
        return;
    }
    ++session->outstanding;
    ++phase->result->submitted;
    if (immediate) { ++phase->result->immediate_successes; }
    else { ++phase->result->pending_returns; }
    if (session->outstanding > phase->result->peak_outstanding) {
        phase->result->peak_outstanding = session->outstanding;
    }
}

static void complete(async_phase *phase, async_request *request, DWORD bytes,
                       DWORD code, uint64_t completed_at, bool valid_time)
{
    dp_io_session *session = phase->session;
    if (session->outstanding == 0 || !dp_async_completion_transition(&request->state)) {
        fail_phase(phase, "Duplicate or unknown completion", ERROR_INVALID_DATA);
        return;
    }
    --session->outstanding;
    ++phase->result->completion_packets;
    if (valid_time && completed_at >= phase->start && completed_at - phase->start >= phase->duration) {
        ++phase->result->late_completions;
    }
    if (valid_time && completed_at > phase->end) { phase->end = completed_at; }
    if (phase->write) {
        if (!dp_write_complete(&session->writes,
                phase->measure ? &session->writes.measurement : &session->writes.warmup, bytes, session->block_size)) {
            fail_phase(phase, "Invalid write completion count", ERROR_INVALID_DATA);
            return;
        }
    }
    if (code == ERROR_OPERATION_ABORTED && (phase->stopped || dp_cancelled(session->cancel))) {
        ++phase->result->cancelled_operations;
        return;
    }
    if (!dp_io_completion_valid(code == ERROR_SUCCESS, (uint32_t)session->block_size, bytes)) {
        ++phase->result->failed_completions;
        if (code == ERROR_SUCCESS) { ++phase->result->partial_completions; }
        fail_phase(phase, "Failed or incomplete asynchronous completion", code == ERROR_SUCCESS ? ERROR_HANDLE_EOF : code);
        return;
    }
    if (!valid_time || completed_at < request->started) {
        fail_phase(phase, "Invalid completion latency", ERROR_INVALID_DATA);
        return;
    }
    if (phase->measure && dp_statistics_record(&phase->statistics, bytes,
            completed_at - request->started) != DP_STATISTICS_OK) {
        fail_phase(phase, "Statistics reservation invariant failed", ERROR_INVALID_DATA);
        return;
    }
    submit(phase, request);
}

static void fallback_drain(async_phase *phase)
{
    dp_io_session *session = phase->session;
    session->poisoned = true;
    /* A permanently broken port cannot be polled indefinitely. Establish kernel
     * completion directly, without claiming a dequeued IOCP notification. */
    for (uint32_t index = 0; index < session->queue_depth; ++index) {
        async_request *request = &phase->requests[index];
        DWORD bytes = 0, code;
        BOOL done;
        uint64_t observed = 0;
        bool valid_time;
        if (request->state != DP_REQUEST_WAITING) { continue; }
        done = GetOverlappedResult(session->file, &request->overlapped, &bytes, TRUE);
        code = done ? ERROR_SUCCESS : GetLastError();
        if (!done && (code == ERROR_IO_INCOMPLETE || code == ERROR_INVALID_HANDLE || code == ERROR_INVALID_PARAMETER)) {
            /* Completion is unprovable: quarantine the request pool/file until
             * process exit instead of risking use-after-free. */
            continue;
        }
        valid_time = now_ticks(&observed);
        complete(phase, request, bytes, code, observed, valid_time);
        --phase->result->completion_packets;
        ++phase->result->fallback_completions;
    }
}

static void run_queue(async_phase *phase)
{
    dp_io_session *session = phase->session;
    uint32_t index;
    /* Seed Q independent slots, then refill only after their packets arrive. */
    for (index = 0; index < session->queue_depth; ++index) {
        submit(phase, &phase->requests[index]);
    }
    for (;;) {
        OVERLAPPED *overlapped = NULL;
        ULONG_PTR key = 0;
        DWORD bytes = 0;
        DWORD code;
        uint64_t completed_at = 0;
        bool done, valid_time;
        BOOL success;
        (void)stop_submissions(phase);
        done = session->outstanding == 0;
        if (done) { break; }
        success = GetQueuedCompletionStatus(session->completion_port, &bytes, &key, &overlapped, 20);
        code = success ? ERROR_SUCCESS : GetLastError();
        valid_time = now_ticks(&completed_at);
        if (overlapped != NULL) {
            uintptr_t address = (uintptr_t)overlapped;
            uintptr_t base = (uintptr_t)phase->requests;
            size_t count = session->queue_depth;
            if (key != 1 || address < base || (address - base) % sizeof(async_request) != 0 ||
                (address - base) / sizeof(async_request) >= count) {
                fail_phase(phase, "Unexpected completion packet", ERROR_INVALID_DATA);
                fallback_drain(phase);
                return;
            } else {
                complete(phase, (async_request *)overlapped, bytes, code, completed_at, valid_time);
            }
        } else if (code != WAIT_TIMEOUT) {
            fail_phase(phase, "Completion port wait failed", code);
            fallback_drain(phase);
            return;
        }
    }
}

bool dp_io_async_phase(dp_io_session *session, bool write, uint32_t seconds, bool measure,
                       dp_phase_result *result, char *error, size_t error_size)
{
    async_phase phase = {0};
    uint32_t index;
    uint64_t count, stride, allocation_size, address;
    void *allocation = NULL;
    bool ok = false;
    memset(result, 0, sizeof(*result));
    result->stop = DP_STOP_ERROR;
    phase.session = session;
    phase.result = result;
    phase.write = write;
    phase.measure = measure;
    if (!dp_io_validate_phase(session, error, error_size)) { return false; }
    if (!session->asynchronous || session->threads != 1 || session->queue_depth == 0 ||
        session->queue_depth > 128 || !dp_u64_multiply(session->queue_depth, session->threads, &count) ||
        count > DP_MAX_OUTSTANDING || !dp_duration_ticks(session->qpc_frequency, seconds, &phase.duration) ||
        !dp_align_up(session->block_size, session->alignment.buffer_alignment, &stride) ||
        !dp_u64_multiply(stride, count, &allocation_size) || allocation_size > DP_MAX_IO_MEMORY ||
        !dp_u64_add(allocation_size, session->alignment.buffer_alignment - 1, &allocation_size)) {
        (void)snprintf(error, error_size, "Invalid asynchronous configuration or padded buffer memory limit.");
        return false;
    }
    phase.requests = calloc((size_t)count, sizeof(*phase.requests));
    if (phase.requests == NULL ||
        (measure && !dp_statistics_init(&phase.statistics, DP_STATISTICS_MAX_SAMPLES))) {
        fail_phase(&phase, "Cannot allocate request metadata or statistics", ERROR_NOT_ENOUGH_MEMORY);
        goto cleanup;
    }
    /* Preparation is complete. Release its buffer before allocating the pool. */
    if (session->allocation != NULL) {
        if (!VirtualFree(session->allocation, 0, MEM_RELEASE)) { goto cleanup; }
        session->allocation = NULL;
        session->buffer = NULL;
    }
    allocation = VirtualAlloc(NULL, (SIZE_T)allocation_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (allocation == NULL || !dp_align_up((uint64_t)(uintptr_t)allocation,
            session->alignment.buffer_alignment, &address)) {
        fail_phase(&phase, "Cannot allocate request buffers", ERROR_NOT_ENOUGH_MEMORY);
        goto cleanup;
    }
    for (index = 0; index < count; ++index) {
        uint64_t seed = UINT64_C(0xd15c202600000002) + index;
        phase.requests[index].buffer = (unsigned char *)(uintptr_t)(address + index * stride);
        /* Touch every page and generate data before starting the phase clock. */
        dp_fill_data(phase.requests[index].buffer, (size_t)session->block_size, &seed);
    }
    if (!dp_offsets_init(&phase.offsets, session->file_size, session->block_size,
                         session->alignment.request_alignment, session->pattern, UINT64_C(0xd15c2026))) { goto cleanup; }
    if (session->completion_port == NULL) {
        session->completion_port = CreateIoCompletionPort(session->file, NULL, 1, session->threads);
        if (session->completion_port == NULL) { goto cleanup; }
    }
    result->stop = DP_STOP_DURATION;
    if (!now_ticks(&phase.start)) {
        fail_phase(&phase, "Cannot start phase clock", ERROR_INVALID_DATA);
        goto cleanup;
    }
    phase.end = phase.start;
    run_queue(&phase);
    if (dp_cancelled(session->cancel) && phase.failure == ERROR_SUCCESS) { result->stop = DP_STOP_CANCELLED; }
    ok = phase.failure == ERROR_SUCCESS && session->outstanding == 0 &&
         result->submitted == result->completion_packets;
    if (measure && phase.statistics.count != 0) {
        /* Include the stop decision and all tail completions, excluding flushing,
         * sorting, and result formatting. */
        result->has_metrics = dp_statistics_summarize(&phase.statistics, session->qpc_frequency,
            phase.end - phase.start, &result->metrics);
        if (!result->has_metrics) { ok = false; }
    }
    if (ok && write && result->stop != DP_STOP_CANCELLED && !FlushFileBuffers(session->file)) {
        phase.failure_operation = "Write phase flush failed";
        phase.failure = GetLastError();
        ok = false;
    }
cleanup:
    /* Every successfully submitted request must have a packet before any of
     * these allocations can be released. The single owner drained the port. */
    result->drained = session->outstanding == 0;
    if (session->poisoned && result->drained && session->completion_port != NULL) {
        (void)CloseHandle(session->completion_port);
        session->completion_port = NULL;
    }
    if (result->drained && allocation != NULL && !VirtualFree(allocation, 0, MEM_RELEASE)) {
        phase.failure_operation = "Cannot release request buffers";
        phase.failure = GetLastError();
        ok = false;
    }
    if (result->drained) { free(phase.requests); }
    dp_statistics_destroy(&phase.statistics);
    if (!ok) {
        result->stop = dp_cancelled(session->cancel) ? DP_STOP_CANCELLED : DP_STOP_ERROR;
        (void)snprintf(error, error_size, "%s (Win32 error %lu).",
            phase.failure_operation != NULL ? phase.failure_operation : "Asynchronous phase setup/accounting failed",
            (unsigned long)(phase.failure != ERROR_SUCCESS ? phase.failure : GetLastError()));
    }
    return ok;
}
