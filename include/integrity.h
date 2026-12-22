#ifndef DISKPULSE_INTEGRITY_H
#define DISKPULSE_INTEGRITY_H
#include "scan.h" /* Reuse bounded latency statistics and read-only SMART data types. */

#define DP_VERIFY_MAX_PASSES 8
#define DP_VERIFY_MAX_RECORDS 64
#define DP_VERIFY_SAMPLES 8
#define DP_VERIFY_PATTERN_VERSION 1
#define DP_VERIFY_EXPORT_CAPACITY ((size_t)1048576)

typedef enum dp_verify_outcome {
    DP_VERIFY_SKIPPED, DP_VERIFY_OK, DP_VERIFY_ARGUMENT, DP_VERIFY_CONFIRMATION,
    DP_VERIFY_BUDGET, DP_VERIFY_UNSUPPORTED, DP_VERIFY_SETUP, DP_VERIFY_WRITE_IO,
    DP_VERIFY_PARTIAL_WRITE, DP_VERIFY_FLUSH, DP_VERIFY_REOPEN, DP_VERIFY_IDENTITY,
    DP_VERIFY_LENGTH, DP_VERIFY_READ_IO, DP_VERIFY_PARTIAL_READ, DP_VERIFY_MISMATCH,
    DP_VERIFY_CANCELLED, DP_VERIFY_THERMAL, DP_VERIFY_MONITOR, DP_VERIFY_CLEANUP, DP_VERIFY_OUTPUT
} dp_verify_outcome;
typedef struct dp_verify_options {
    wchar_t drive, directory[260];
    uint64_t size, max_write, seed;
    uint32_t block_size, passes, rereads, max_rereads, temperature_limit, temperature_interval;
    bool confirmed, seed_explicit, write_through, no_health;
    dp_output_format output;
} dp_verify_options;
typedef struct dp_verify_fault { dp_verify_outcome outcome; uint32_t windows_error; } dp_verify_fault;
typedef struct dp_verify_transfer { bool issued, success; uint32_t bytes; dp_verify_fault fault; } dp_verify_transfer;
typedef struct dp_verify_ledger { uint64_t limit, planned, reserved, attempted, transferred, successful; } dp_verify_ledger;
typedef struct dp_verify_sample { uint64_t offset; unsigned char expected, observed; } dp_verify_sample;
typedef struct dp_verify_mismatch {
    uint32_t pass; uint64_t block_offset, first_offset, bytes, bits;
    size_t sample_count; dp_verify_sample samples[DP_VERIFY_SAMPLES];
} dp_verify_mismatch;
typedef struct dp_verify_pass {
    dp_verify_outcome outcome; uint32_t windows_error;
    bool attempted, created, flush_attempted, flushed, reopen_attempted, reopened, cleanup_verified;
    uint64_t write_reserved, write_attempted, write_transferred, written, read_attempted, read_transferred, read_complete;
    uint64_t compared, matching, mismatched, mismatch_blocks, first_mismatch;
    uint64_t reread_requests, reread_transferred, reread_matching, reread_mismatched, reread_errors;
    dp_verify_outcome reread_stop; uint32_t reread_error;
    bool has_mismatch;
    double write_seconds, read_seconds, flush_seconds, generation_seconds, comparison_seconds;
    dp_scan_latency write_latency, read_latency;
    uint32_t cleanup_error; wchar_t temporary_path[640];
} dp_verify_pass;
typedef struct dp_verify_target {
    wchar_t volume[64]; dp_physical_disk disk; uint64_t capacity;
    dp_alignment alignment;
} dp_verify_target;
typedef struct dp_verify_report {
    dp_verify_options options; dp_verify_target target; dp_verify_ledger writes;
    dp_verify_outcome outcome, primary_outcome, secondary_outcome; uint32_t windows_error, secondary_windows_error; int exit_code;
    uint32_t attempted_passes, completed_passes, successful_passes, failed_passes, skipped_passes;
    uint64_t frequency, compared, matching, mismatched, mismatch_blocks, first_mismatch;
    bool has_mismatch, cleanup_verified, invalid_transfer_count;
    dp_verify_pass passes[DP_VERIFY_MAX_PASSES];
    dp_verify_mismatch records[DP_VERIFY_MAX_RECORDS]; size_t record_count; uint64_t dropped_records;
    uint64_t temperature_polls, temperature_valid_samples; uint16_t maximum_kelvin;
    dp_health_temperature temperature;
    dp_scan_health_sample before, after;
    uint32_t before_health_cleanup_error, after_health_cleanup_error;
} dp_verify_report;

/* The engine receives an owned-file-only backend; no raw-device HANDLE interface. */
typedef struct dp_verify_backend {
    void *context; uint64_t frequency;
    bool (*open)(void *, const dp_verify_options *, dp_verify_ledger *, uint32_t, dp_verify_target *, wchar_t *, size_t, dp_verify_fault *);
    dp_verify_transfer (*transfer)(void *, bool, uint64_t, void *, uint32_t);
    bool (*flush)(void *, dp_verify_fault *);
    bool (*reopen)(void *, dp_verify_fault *);
    bool (*validate)(void *, uint64_t, dp_verify_fault *);
    bool (*close)(void *, dp_verify_fault *);
    bool (*clock)(void *, uint64_t *);
    bool (*cancelled)(void *);
    bool (*temperature)(void *, dp_health_temperature *);
    void (*health)(void *, dp_scan_health_sample *, uint32_t *cleanup_error);
    bool (*progress)(void *, uint32_t, bool, uint64_t, uint64_t);
} dp_verify_backend;

bool dp_verify_requested(int argc, const wchar_t *const argv[]);
bool dp_verify_parse_cli(int argc, const wchar_t *const argv[], dp_verify_options *, char *, size_t);
bool dp_verify_plan(const dp_verify_options *, uint64_t *planned);
bool dp_verify_reserve(dp_verify_ledger *, uint64_t bytes);
bool dp_verify_pattern(void *, size_t, uint64_t offset, uint64_t seed, uint32_t pass, uint32_t version);
bool dp_verify_compare(dp_verify_report *, dp_verify_pass *, uint32_t pass, uint64_t offset,
                       const unsigned char *actual, const unsigned char *expected, size_t length);
void dp_verify_execute(const dp_verify_options *, const dp_verify_backend *, dp_verify_report *);
const char *dp_verify_outcome_name(dp_verify_outcome);
int dp_verify_exit(dp_verify_outcome);
bool dp_verify_print(const dp_verify_report *, FILE *);
bool dp_verify_serialize(const dp_verify_report *, dp_output_format, char *, size_t, size_t *);
bool dp_verify_native_backend(dp_verify_backend *, dp_cancel *);
void dp_verify_native_destroy(dp_verify_backend *);
int dp_verify_run(const dp_verify_options *);
#endif
