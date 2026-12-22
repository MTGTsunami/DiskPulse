#include "benchmark.h"
#include "health.h"
#include "scan.h"
#include "integrity.h"

#include <stdio.h>

int wmain(int argc, wchar_t *argv[])
{
    dp_config config;
    char error[256];
    if (dp_verify_requested(argc,(const wchar_t *const *)argv)) {
        dp_verify_options verify;
        if (!dp_verify_parse_cli(argc,(const wchar_t *const *)argv,&verify,error,sizeof(error))) {
            (void)fprintf(stderr,"DiskPulse: %s\n",error); return DP_EXIT_ARGUMENT;
        }
        return dp_verify_run(&verify);
    }
    if (dp_scan_requested(argc, (const wchar_t *const *)argv)) {
        dp_scan_options scan;
        if (!dp_scan_parse_cli(argc, (const wchar_t *const *)argv, &scan, error, sizeof(error))) {
            (void)fprintf(stderr, "DiskPulse: %s\n", error); return DP_EXIT_ARGUMENT;
        }
        return dp_scan_run(&scan);
    }
    /* Dispatch before benchmark parsing/configuration. Health can never require
     * confirmation, create a test file, or fall back to benchmark execution. */
    if (dp_health_requested(argc, (const wchar_t *const *)argv)) {
        dp_health_options health;
        if (!dp_health_parse_cli(argc, (const wchar_t *const *)argv, &health, error, sizeof(error))) {
            (void)fprintf(stderr, "DiskPulse: %s\n", error); return DP_EXIT_ARGUMENT;
        }
        return dp_health_run(&health);
    }
    dp_cli_result result = dp_parse_cli(argc, (const wchar_t *const *)argv,
                                        &config, error, sizeof(error));
    switch (result) {
    case DP_CLI_HELP:
        dp_print_help();
        return fflush(stdout) == 0 && !ferror(stdout) ? DP_EXIT_OK : DP_EXIT_IO;
    case DP_CLI_VERSION:
        (void)puts("DiskPulse " DP_VERSION);
        return fflush(stdout) == 0 && !ferror(stdout) ? DP_EXIT_OK : DP_EXIT_IO;
    case DP_CLI_RUN:
        return dp_benchmark_run(&config);
    case DP_CLI_ERROR:
    default:
        (void)fprintf(stderr, "DiskPulse: %s\nUse --help for usage.\n", error);
        return DP_EXIT_ARGUMENT;
    }
}
