#ifndef DISKPULSE_BENCHMARK_H
#define DISKPULSE_BENCHMARK_H

#include "io_engine.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

#define DP_VERSION "0.8.0-phase8"
#define DP_MIB UINT64_C(1048576)
#define DP_GIB UINT64_C(1073741824)
#define DP_MAX_FILE_SIZE (UINT64_C(1024) * DP_GIB)
#define DP_MAX_IO_MEMORY (UINT64_C(256) * DP_MIB)
#define DP_MAX_OUTSTANDING UINT64_C(512)
#define DP_FREE_SPACE_RESERVE DP_GIB

enum { DP_EXIT_OK = 0, DP_EXIT_ARGUMENT = 2, DP_EXIT_UNAVAILABLE = 3,
       DP_EXIT_IO = 4, DP_EXIT_CONFIRMATION = 5, DP_EXIT_INCOMPLETE = 6, DP_EXIT_CANCELLED = 130 };

typedef struct dp_profile {
    const wchar_t *id;
    const wchar_t *label;
    dp_access_pattern pattern;
    uint64_t block_size;
    uint32_t queue_depth;
    uint32_t threads;
} dp_profile;

typedef enum dp_output_format {
    DP_OUTPUT_TEXT,
    DP_OUTPUT_CSV,
    DP_OUTPUT_JSON
} dp_output_format;

typedef struct dp_config {
    wchar_t drive;
    size_t profile_index;
    dp_access_pattern pattern;
    uint64_t file_size;
    uint64_t block_size;
    uint64_t write_budget;
    uint32_t duration_seconds;
    uint32_t warmup_seconds;
    uint32_t queue_depth;
    uint32_t threads;
    bool run_read;
    bool run_write;
    bool write_through;
    dp_output_format output;
    bool confirm_writes;
    bool synchronous;
    bool all_profiles;
    bool block_override;
    bool queue_override;
    bool require_complete;
    uint32_t repetitions;
    wchar_t directory[260];
} dp_config;

typedef enum dp_cli_result {
    DP_CLI_RUN,
    DP_CLI_HELP,
    DP_CLI_VERSION,
    DP_CLI_ERROR
} dp_cli_result;

const dp_profile *dp_profiles(size_t *count);
void dp_config_defaults(dp_config *config);
bool dp_config_validate(const dp_config *config, char *error, size_t error_size);
/* Only commit config on success; errors never leave a partially parsed plan. */
dp_cli_result dp_parse_cli(int argc, const wchar_t *const argv[], dp_config *config,
                           char *error, size_t error_size);
void dp_print_help(void);
int dp_benchmark_run(const dp_config *config);

#endif
