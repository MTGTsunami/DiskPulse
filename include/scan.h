#ifndef DISKPULSE_SCAN_H
#define DISKPULSE_SCAN_H

#include "health.h"

#define DP_SCAN_HIST_BINS 4097
#define DP_SCAN_MAX_THRESHOLDS 16
#define DP_SCAN_MAX_EVENTS 256
#define DP_SCAN_MAP_REGIONS 256
#define DP_SCAN_EXPORT_CAPACITY ((size_t)1048576)
#define DP_SCAN_HEALTH_FIELDS 8
#define DP_SCAN_DEFAULT_ERROR_LIMIT 16
#define DP_SCAN_MAX_ERROR_LIMIT 1024

typedef enum dp_scan_status { DP_SCAN_COMPLETED, DP_SCAN_CANCELLED, DP_SCAN_PARTIAL, DP_SCAN_FAILED, DP_SCAN_UNSUPPORTED,
    DP_SCAN_THERMAL_STOP, DP_SCAN_MONITOR_FAILED, DP_SCAN_ERROR_LIMIT } dp_scan_status;
typedef enum dp_scan_error_kind {
    DP_SCAN_READ_FAILURE, DP_SCAN_IO_UNVERIFIED, DP_SCAN_ACCESS_ERROR, DP_SCAN_PARAMETER_ERROR,
    DP_SCAN_REMOVED, DP_SCAN_UNSUPPORTED_ERROR, DP_SCAN_ABORTED, DP_SCAN_PARTIAL_READ, DP_SCAN_OTHER_ERROR
} dp_scan_error_kind;
typedef enum dp_scan_region_state { DP_SCAN_GOOD, DP_SCAN_SLOW, DP_SCAN_UNREADABLE, DP_SCAN_UNVERIFIED, DP_SCAN_UNSCANNED } dp_scan_region_state;
typedef enum dp_scan_identity_state {
    DP_SCAN_ID_UNRESOLVED, DP_SCAN_ID_RESOLVED, DP_SCAN_ID_VERIFIED,
    DP_SCAN_ID_QUERY_FAILED, DP_SCAN_ID_MISMATCH
} dp_scan_identity_state;
typedef enum dp_scan_cleanup_state {
    DP_SCAN_CLEANUP_UNKNOWN, DP_SCAN_CLEANUP_NONE_OPENED, DP_SCAN_CLEANUP_CLOSED, DP_SCAN_CLEANUP_FAILED
} dp_scan_cleanup_state;
typedef struct dp_scan_cleanup {
    dp_scan_cleanup_state state;
    uint32_t opened, closed, windows_error;
} dp_scan_cleanup;

typedef struct dp_scan_options {
    bool by_drive, full, confirmed, subdivide, no_health;
    wchar_t drive;
    uint32_t disk, block_size, retries, max_extra_requests, slow_ms;
    uint32_t max_consecutive_errors, temperature_limit, temperature_interval;
    uint64_t offset, length, rate_limit;
    uint32_t thresholds[DP_SCAN_MAX_THRESHOLDS];
    size_t threshold_count;
    dp_output_format output;
} dp_scan_options;
typedef struct dp_scan_target {
    wchar_t path[128];
    wchar_t volume[64];
    bool volume_scope, verified; /* verified = geometry/topology/range ready before reads */
    bool open_attempted, disk_resolved, number_verified;
    dp_scan_identity_state identity_state;
    /* disk/partition are observations, valid only when disk_resolved is true.
     * Requested identity stays in options; never infer disk 0 from zero fill. */
    uint32_t disk, partition, logical_sector, physical_sector, sector_offset;
    uint64_t capacity, physical_start;
    dp_physical_disk metadata;
} dp_scan_target;
typedef struct dp_scan_latency {
    uint64_t bins[DP_SCAN_HIST_BINS], count, minimum, maximum;
    double sum_ticks, correction;
    uint64_t display[DP_SCAN_MAX_THRESHOLDS + 1];
    uint64_t over_ms[4];
} dp_scan_latency;
typedef struct dp_scan_event {
    uint64_t offset, length, transferred, latency_ticks;
    double elapsed_seconds;
    uint32_t error;
    dp_scan_error_kind kind;
    dp_scan_region_state region_state;
} dp_scan_event;
typedef struct dp_scan_region {
    uint64_t offset, length, good, slow, unreadable, unverified, slow_observations;
} dp_scan_region;
typedef struct dp_scan_health_sample {
    bool attempted, valid;
    dp_health_state state;
    uint32_t error, property;
    char model[256], firmware[64];
    dp_health_field fields[DP_SCAN_HEALTH_FIELDS];
} dp_scan_health_sample;
typedef struct dp_scan_report {
    dp_scan_options options;
    dp_scan_target target;
    dp_scan_status status;
    int exit_code;
    uint32_t error;
    char message[256], started_utc[40];
    uint64_t frequency, attempted_bytes, transferred_bytes, good_bytes, unreadable_bytes, unverified_bytes;
    uint64_t requests, read_errors, slow_requests, retries, subdivisions, subdivision_requests, extra_requests;
    uint64_t initial_read_errors, temperature_polls, temperature_valid_samples;
    uint32_t consecutive_initial_errors, peak_consecutive_initial_errors;
    dp_health_temperature temperature;
    uint16_t maximum_temperature_kelvin;
    double temperature_last_elapsed;
    uint64_t current_offset, dropped_errors, dropped_slow, dropped_ranges;
    double elapsed_seconds;
    dp_scan_latency latency;
    dp_scan_event errors[DP_SCAN_MAX_EVENTS], slow[DP_SCAN_MAX_EVENTS], failed_ranges[DP_SCAN_MAX_EVENTS];
    size_t error_count, slow_count, failed_range_count;
    dp_scan_region map[DP_SCAN_MAP_REGIONS];
    size_t map_count;
    uint64_t map_stride;
    dp_scan_health_sample before, after;
    bool end_identity_verified, cleanup_verified;
    dp_scan_cleanup cleanup; /* Raw scan handle only; health uses access-0 handles. */
} dp_scan_report;

/* The engine receives only read/clock/cancellation callbacks, never a writable
 * native handle. Tests supply a simulated reader; production uses scan_device.c. */
typedef struct dp_scan_backend {
    void *context;
    bool (*read)(void *, uint64_t, void *, uint32_t, uint32_t *, uint32_t *);
    bool (*clock)(void *, uint64_t *);
    bool (*cancelled)(void *);
    void (*sleep)(void *, uint32_t);
    void (*utc)(void *, char *, size_t);
    bool (*progress)(void *, const dp_scan_report *, double, double);
    void *progress_context;
    bool (*temperature)(void *, dp_health_temperature *);
    uint64_t frequency;
    dp_scan_cleanup cleanup; /* Retained even when open/initialization fails. */
} dp_scan_backend;

bool dp_scan_requested(int argc, const wchar_t *const argv[]);
bool dp_scan_parse_cli(int argc, const wchar_t *const argv[], dp_scan_options *options, char *error, size_t size);
bool dp_scan_range(const dp_scan_options *options, const dp_scan_target *target, uint64_t *length);
bool dp_scan_geometry_valid(const dp_scan_target *target);
dp_scan_error_kind dp_scan_classify(uint32_t error, bool partial);
const char *dp_scan_error_name(dp_scan_error_kind kind);
const char *dp_scan_status_name(dp_scan_status status);
const char *dp_scan_identity_name(dp_scan_identity_state state);
const char *dp_scan_cleanup_name(dp_scan_cleanup_state state);
bool dp_scan_latency_add(dp_scan_latency *latency, uint64_t ticks, uint64_t frequency, const dp_scan_options *options);
bool dp_scan_percentile(const dp_scan_latency *latency, unsigned int permille, uint64_t *upper_ticks);
bool dp_scan_exceeds_ms(uint64_t ticks, uint64_t frequency, uint32_t milliseconds);
void dp_scan_execute(const dp_scan_options *options, const dp_scan_target *target, const dp_scan_backend *backend, dp_scan_report *report);

/* Native raw-reader interface. These functions never write, lock or dismount. */
bool dp_scan_device_open(const dp_scan_options *options, dp_cancel *cancel, dp_scan_target *target,
                         dp_scan_backend *backend, uint32_t *error, char *message, size_t size);
bool dp_scan_device_verify(const dp_scan_options *options, dp_scan_target *target, const dp_scan_backend *backend);
bool dp_scan_device_close(dp_scan_backend *backend);
bool dp_scan_print(const dp_scan_report *report, FILE *stream);
bool dp_scan_serialize(const dp_scan_report *report, dp_output_format format, char *buffer, size_t capacity, size_t *length);
int dp_scan_run(const dp_scan_options *options);
const char *dp_snapshot_field_name(size_t index);
const char *dp_snapshot_comparison(const dp_scan_health_sample *, const dp_scan_health_sample *, bool identity_verified, size_t index);

#endif
