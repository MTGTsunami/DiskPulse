#ifndef DISKPULSE_SUITE_H
#define DISKPULSE_SUITE_H

#include "benchmark.h"
#include "disk_info.h"
#include <stdio.h>

#define DP_MAX_RESULTS 80
#define DP_MAX_AGGREGATES 8

typedef enum dp_run_status {
    DP_RUN_COMPLETE, DP_RUN_LIMITED_BUDGET, DP_RUN_LIMITED_SAMPLES,
    DP_RUN_SKIPPED_BUDGET, DP_RUN_CANCELLED, DP_RUN_ERROR, DP_RUN_SKIPPED_ERROR
} dp_run_status;

typedef struct dp_run_result {
    size_t profile_index;
    uint32_t repetition;
    uint64_t block_size;
    uint32_t queue_depth;
    bool write;
    dp_run_status status;
    bool warmup_attempted;
    bool measurement_attempted;
    dp_phase_result warmup;
    dp_phase_result measurement;
    uint64_t written_bytes;
    uint64_t reserved_bytes;
} dp_run_result;

typedef struct dp_aggregate {
    size_t profile_index;
    bool write;
    uint32_t planned;
    uint32_t included;
    dp_metrics metrics; /* No pooled percentiles: these fields remain zero. */
} dp_aggregate;

typedef struct dp_suite_report {
    dp_config config;
    dp_disk_info device;
    dp_run_result results[DP_MAX_RESULTS];
    size_t result_count;
    dp_aggregate aggregates[DP_MAX_AGGREGATES];
    size_t aggregate_count;
    dp_write_accounting writes;
    uint64_t qpc_frequency;
    bool file_created;
    bool target_verified;
    bool cleanup_verified;
    bool complete;
    int exit_code;
    char error[256]; /* Static application diagnostics; no personal paths. */
} dp_suite_report;

bool dp_suite_plan(const dp_config *config, dp_suite_report *report, char *error, size_t size);
bool dp_suite_aggregate(dp_suite_report *report);
int dp_suite_execute(const dp_config *config, dp_cancel *cancel, dp_suite_report *report, FILE *progress);
const char *dp_run_status_name(dp_run_status status);
dp_run_status dp_measurement_status(const dp_phase_result *result);
int dp_suite_finalize(dp_suite_report *report);
const char *dp_suite_outcome(const dp_suite_report *report);

#endif
