#ifndef DISKPULSE_IO_ENGINE_H
#define DISKPULSE_IO_ENGINE_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <windows.h>
#include "statistics.h"

typedef enum dp_access_pattern {
    DP_ACCESS_SEQUENTIAL,
    DP_ACCESS_RANDOM
} dp_access_pattern;

/* One generator per worker; callers must not mutate its fields after init. */
typedef struct dp_offsets {
    uint64_t block_count;
    uint64_t block_size;
    uint64_t next_block;
    uint64_t random_state;
    dp_access_pattern pattern;
} dp_offsets;

bool dp_offsets_init(dp_offsets *offsets, uint64_t file_size, uint64_t block_size,
                     uint64_t alignment, dp_access_pattern pattern, uint64_t seed);
bool dp_offsets_next(dp_offsets *offsets, uint64_t *offset);
bool dp_io_engine_available(void);

typedef struct dp_cancel {
    volatile LONG requested;
} dp_cancel;

typedef struct dp_alignment {
    uint32_t logical_sector;
    uint32_t physical_sector;
    uint64_t request_alignment;
    uint64_t buffer_alignment;
} dp_alignment;

typedef struct dp_write_accounting {
    uint64_t limit;
    uint64_t reserved;
    uint64_t completed;
    uint64_t preparation;
    uint64_t warmup;
    uint64_t measurement;
} dp_write_accounting;

typedef enum dp_stop_reason {
    DP_STOP_DURATION, DP_STOP_BUDGET, DP_STOP_SAMPLES, DP_STOP_CANCELLED, DP_STOP_ERROR
} dp_stop_reason;

typedef struct dp_phase_result {
    dp_stop_reason stop;
    bool has_metrics;
    dp_metrics metrics;
    uint64_t submitted;
    uint64_t completion_packets;
    uint64_t immediate_successes;
    uint64_t pending_returns;
    uint64_t cancelled_operations;
    uint64_t peak_outstanding;
    uint64_t rejected_submissions;
    uint64_t failed_completions;
    uint64_t partial_completions;
    uint64_t late_completions;
    uint64_t fallback_completions;
    bool drained;
} dp_phase_result;

/* Single I/O owner. The controller sets the token; the owner cancels/drains
 * overlapped requests. Synchronous reference I/O also supports CancelSynchronousIo.
 * Never close this session concurrently with a running phase. */
typedef struct dp_io_session {
    HANDLE file;
    HANDLE completion_port;
    HANDLE sync_event;
    OVERLAPPED *sync_request;
    HANDLE directories[64];
    size_t directory_count;
    wchar_t directory[512];
    wchar_t volume[64];
    wchar_t path[640];
    wchar_t absolute_path[640];
    wchar_t requested_drive;
    ULONGLONG volume_serial;
    void *allocation;
    unsigned char *buffer;
    dp_alignment alignment;
    dp_write_accounting writes;
    dp_cancel *cancel;
    uint64_t file_size;
    uint64_t block_size;
    uint64_t qpc_frequency;
    uint64_t cluster_size;
    uint64_t outstanding;
    uint32_t queue_depth;
    uint32_t threads;
    dp_access_pattern pattern;
    bool prepared;
    bool created;
    bool cleanup_verified;
    bool asynchronous;
    bool poisoned; /* No new phases after a completion infrastructure failure. */
} dp_io_session;

struct dp_config;
void dp_cancel_request(dp_cancel *cancel);
bool dp_cancelled(dp_cancel *cancel);
bool dp_write_reserve(dp_write_accounting *writes, uint64_t bytes);
bool dp_write_complete(dp_write_accounting *writes, uint64_t *phase_bytes, uint64_t bytes, uint64_t requested);
bool dp_space_sufficient(uint64_t available, uint64_t total, uint64_t required);
bool dp_alignment_resolve(uint32_t logical, uint32_t physical, uint32_t mask,
                          dp_alignment *alignment);
bool dp_io_request_valid(const dp_alignment *alignment, uintptr_t address,
                          uint64_t offset, uint64_t length, uint64_t file_size);
bool dp_duration_ticks(uint64_t frequency, uint32_t seconds, uint64_t *ticks);
bool dp_io_completion_valid(bool succeeded, uint32_t requested, uint32_t completed);
void dp_fill_data(void *buffer, size_t length, uint64_t *state);
/* Open/prepare/phase/close execute on one owner. Always close after errors.
 * dp_io_phase is the native synchronous QD1 reference; dp_io_async_phase uses IOCP. */
bool dp_io_open(dp_io_session *session, const struct dp_config *config, dp_cancel *cancel,
                char *error, size_t error_size);
bool dp_io_prepare(dp_io_session *session, char *error, size_t error_size);
bool dp_io_phase(dp_io_session *session, bool write, uint32_t seconds, bool measure,
                 dp_phase_result *result, char *error, size_t error_size);
bool dp_io_close(dp_io_session *session, char *error, size_t error_size);
const char *dp_stop_name(dp_stop_reason stop);
bool dp_volume_path_matches(const wchar_t *volume, const wchar_t *path);
bool dp_io_verify_target(dp_io_session *session, char *error, size_t error_size);
bool dp_cleanup_probe(const wchar_t *path, DWORD *error);
HANDLE dp_open_pinned_directory(const wchar_t *path);
bool dp_native_volume_mapping(const wchar_t *mapping);
bool dp_io_validate_phase(dp_io_session *session, char *error, size_t error_size);
/* Shared audited directory pins / reserve check; no file creation or data I/O. */
bool dp_io_pin_directory(dp_io_session *session, const struct dp_config *config, char *error, size_t error_size);
bool dp_io_check_space(dp_io_session *session, uint64_t remaining, char *error, size_t error_size);
bool dp_io_async_phase(dp_io_session *session, bool write, uint32_t seconds, bool measure,
                       dp_phase_result *result, char *error, size_t error_size);
/* Pure scheduling decisions, also used by the deterministic unit tests. */
bool dp_async_expects_packet(bool immediate_success, DWORD error);
bool dp_async_sample_room(size_t completed, uint64_t outstanding, size_t capacity);
typedef enum dp_request_state { DP_REQUEST_IDLE, DP_REQUEST_WAITING } dp_request_state;
typedef enum dp_issue_result { DP_ISSUE_ACCEPTED, DP_ISSUE_REJECTED, DP_ISSUE_INVALID } dp_issue_result;
dp_issue_result dp_async_issue_transition(dp_request_state *state, bool immediate, DWORD error);
bool dp_async_completion_transition(dp_request_state *state);

#endif
