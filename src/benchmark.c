#include "benchmark.h"
#include "utils.h"
#include "suite.h"
#include "report.h"

#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <stdlib.h>
#include <fcntl.h>
#include <io.h>

static const dp_profile profiles[] = {
    {L"seq1m-q8t1", L"SEQ1M Q8T1", DP_ACCESS_SEQUENTIAL, DP_MIB, 8, 1},
    {L"seq1m-q1t1", L"SEQ1M Q1T1", DP_ACCESS_SEQUENTIAL, DP_MIB, 1, 1},
    {L"rnd4k-q32t1", L"RND4K Q32T1", DP_ACCESS_RANDOM, 4096, 32, 1},
    {L"rnd4k-q1t1", L"RND4K Q1T1", DP_ACCESS_RANDOM, 4096, 1, 1}
};

static bool fail(char *error, size_t error_size, const char *message)
{
    if (error != NULL && error_size != 0) {
        (void)snprintf(error, error_size, "%s", message);
    }
    return false;
}

const dp_profile *dp_profiles(size_t *count)
{
    if (count != NULL) {
        *count = sizeof(profiles) / sizeof(profiles[0]);
    }
    return profiles;
}

void dp_config_defaults(dp_config *config)
{
    if (config != NULL) {
        memset(config, 0, sizeof(*config));
        config->drive = L'C';
        config->profile_index = 1;
        config->pattern = DP_ACCESS_SEQUENTIAL;
        config->file_size = 64 * DP_MIB;
        config->block_size = DP_MIB;
        config->write_budget = 256 * DP_MIB;
        config->duration_seconds = 1;
        config->queue_depth = 1;
        config->threads = 1;
        config->repetitions = 1;
        config->run_read = true;
        config->run_write = true;
        config->output = DP_OUTPUT_TEXT;
    }
}

bool dp_config_validate(const dp_config *config, char *error, size_t error_size)
{
    uint64_t outstanding;
    uint64_t buffer_bytes;
    uint64_t minimum_budget;
    if (error != NULL && error_size != 0) {
        error[0] = '\0';
    }
    if (config == NULL) {
        return fail(error, error_size, "Missing configuration.");
    }
    if (config->repetitions < 1 || config->repetitions > 10) {
        return fail(error, error_size, "Repetitions must be 1-10.");
    }
    if (config->drive < L'A' || config->drive > L'Z') {
        return fail(error, error_size, "Drive must be a local drive letter A-Z.");
    }
    if (config->directory[0] != L'\0' && !dp_directory_syntax(config->directory, config->drive)) {
        return fail(error, error_size, "Directory must be an absolute local path on the selected drive, without aliases.");
    }
    if (config->profile_index >= sizeof(profiles) / sizeof(profiles[0]) ||
        config->pattern != profiles[config->profile_index].pattern) {
        return fail(error, error_size, "Invalid profile or access pattern.");
    }
    if (config->file_size < DP_MIB || config->file_size > DP_MAX_FILE_SIZE) {
        return fail(error, error_size, "File size must be between 1 MiB and 1 TiB.");
    }
    if (!dp_is_power_of_two(config->block_size) || config->block_size < 512 ||
        config->block_size > 16 * DP_MIB) {
        return fail(error, error_size, "Block size must be a power of two from 512 bytes to 16 MiB.");
    }
    if (config->file_size < config->block_size || config->file_size % config->block_size != 0) {
        return fail(error, error_size, "File size must be an exact multiple of block size.");
    }
    if (config->duration_seconds < 1 || config->duration_seconds > 60 || config->warmup_seconds > 30) {
        return fail(error, error_size, "Duration must be 1-60 seconds and warmup 0-30 seconds (whole seconds).");
    }
    if (config->queue_depth < 1 || config->queue_depth > 128 || config->threads < 1 || config->threads > 16) {
        return fail(error, error_size, "Queue depth must be 1-128 per thread; threads must be 1-16.");
    }
    if (!dp_u64_multiply(config->queue_depth, config->threads, &outstanding) ||
        outstanding > DP_MAX_OUTSTANDING ||
        !dp_u64_multiply(outstanding, config->block_size, &buffer_bytes) || buffer_bytes > DP_MAX_IO_MEMORY) {
        return fail(error, error_size, "Configuration exceeds 512 outstanding requests or 256 MiB of I/O buffers.");
    }
    if (!config->run_read && !config->run_write) {
        return fail(error, error_size, "At least one workload must be selected.");
    }
    if (config->output != DP_OUTPUT_TEXT && config->output != DP_OUTPUT_CSV && config->output != DP_OUTPUT_JSON) {
        return fail(error, error_size, "Invalid output format.");
    }
    /* Read-only still needs a completely initialized, owned test file. */
    if (!dp_u64_add(config->file_size, config->run_write ? config->block_size : 0, &minimum_budget) ||
        config->write_budget < minimum_budget || config->write_budget > DP_MAX_FILE_SIZE) {
        return fail(error, error_size,
                    "Write budget must cover file preparation plus one write block if enabled, and be at most 1 TiB.");
    }
    return true;
}

typedef enum option_id {
    OPT_DRIVE, OPT_SIZE, OPT_DURATION, OPT_WARMUP, OPT_PROFILE, OPT_BLOCK,
    OPT_QUEUE, OPT_THREADS, OPT_READ, OPT_WRITE, OPT_THROUGH, OPT_CSV, OPT_JSON,
    OPT_BUDGET, OPT_HELP, OPT_VERSION, OPT_CONFIRM, OPT_DIRECTORY, OPT_SYNC, OPT_REPETITIONS, OPT_REQUIRE_COMPLETE, OPT_COUNT
} option_id;

typedef struct option_spec {
    const wchar_t *name;
    bool needs_value;
} option_spec;

static const option_spec options[OPT_COUNT] = {
    {L"--drive", true}, {L"--size", true}, {L"--duration", true},
    {L"--warmup", true}, {L"--profile", true}, {L"--block-size", true},
    {L"--queue-depth", true}, {L"--threads", true}, {L"--read-only", false},
    {L"--write-only", false}, {L"--write-through", false}, {L"--csv", false},
    {L"--json", false}, {L"--write-budget", true}, {L"--help", false}, {L"--version", false},
    {L"--confirm-writes", false}, {L"--directory", true}, {L"--sync", false}, {L"--repetitions", true},
    {L"--require-complete", false}
};

static bool parse_drive(const wchar_t *value, wchar_t *drive)
{
    size_t length = wcslen(value);
    wchar_t letter = value[0];
    if (letter >= L'a' && letter <= L'z') {
        letter = (wchar_t)(letter - L'a' + L'A');
    }
    if (letter < L'A' || letter > L'Z' || length < 1 || length > 3 ||
        (length >= 2 && value[1] != L':') || (length == 3 && value[2] != L'\\')) {
        return false;
    }
    *drive = letter;
    return true;
}

static bool parse_u32(const wchar_t *value, uint32_t *number)
{
    uint64_t parsed;
    if (!dp_parse_u64(value, &parsed) || parsed > UINT32_MAX) {
        return false;
    }
    *number = (uint32_t)parsed;
    return true;
}

static bool parse_profile(const wchar_t *value, size_t *profile_index)
{
    size_t index;
    for (index = 0; index < sizeof(profiles) / sizeof(profiles[0]); ++index) {
        if (wcscmp(value, profiles[index].id) == 0 || wcscmp(value, profiles[index].label) == 0) {
            *profile_index = index;
            return true;
        }
    }
    return false;
}

dp_cli_result dp_parse_cli(int argc, const wchar_t *const argv[], dp_config *config,
                           char *error, size_t error_size)
{
    bool seen[OPT_COUNT] = {false};
    dp_config parsed;
    int argument;
    if (error != NULL && error_size != 0) {
        error[0] = '\0';
    }
    if (config == NULL || argc < 1 || argc > 64 || argv == NULL) {
        (void)fail(error, error_size, "Invalid argument list (maximum 64 arguments).");
        return DP_CLI_ERROR;
    }
    dp_config_defaults(&parsed);
    for (argument = 1; argument < argc; ++argument) {
        size_t option;
        bool valid = true;
        const wchar_t *value = L"";
        if (argv[argument] == NULL) {
            (void)fail(error, error_size, "Missing argument.");
            return DP_CLI_ERROR;
        }
        for (option = 0; option < OPT_COUNT; ++option) {
            if (wcscmp(argv[argument], options[option].name) == 0) {
                break;
            }
        }
        if (option == OPT_COUNT || seen[option]) {
            (void)fail(error, error_size, "Unknown or duplicate option. Use --help for usage.");
            return DP_CLI_ERROR;
        }
        seen[option] = true;
        if (options[option].needs_value) {
            if (++argument >= argc || argv[argument] == NULL || argv[argument][0] == L'\0') {
                (void)fail(error, error_size, "Option requires a nonempty value.");
                return DP_CLI_ERROR;
            }
            value = argv[argument];
        }
        switch (option) {
        case OPT_DRIVE: valid = parse_drive(value, &parsed.drive); break;
        case OPT_SIZE: valid = dp_parse_size(value, &parsed.file_size); break;
        case OPT_DURATION: valid = parse_u32(value, &parsed.duration_seconds); break;
        case OPT_WARMUP: valid = parse_u32(value, &parsed.warmup_seconds); break;
        case OPT_PROFILE:
            parsed.all_profiles = wcscmp(value, L"all") == 0;
            valid = parsed.all_profiles || parse_profile(value, &parsed.profile_index);
            break;
        case OPT_BLOCK: valid = dp_parse_size(value, &parsed.block_size); break;
        case OPT_QUEUE: valid = parse_u32(value, &parsed.queue_depth); break;
        case OPT_THREADS: valid = parse_u32(value, &parsed.threads); break;
        case OPT_THROUGH: parsed.write_through = true; break;
        case OPT_BUDGET: valid = dp_parse_size(value, &parsed.write_budget); break;
        case OPT_CONFIRM: parsed.confirm_writes = true; break;
        case OPT_SYNC: parsed.synchronous = true; break;
        case OPT_REQUIRE_COMPLETE: parsed.require_complete = true; break;
        case OPT_REPETITIONS: valid = parse_u32(value, &parsed.repetitions); break;
        case OPT_DIRECTORY:
            valid = wcslen(value) < 260;
            if (valid) {
                (void)swprintf(parsed.directory, 260, L"%ls", value);
            }
            break;
        default: break; /* Flag conflicts are checked after the whole argument list. */
        }
        if (!valid) {
            if (error != NULL && error_size != 0) {
                (void)snprintf(error, error_size, "Invalid or overflowing value for %ls.", options[option].name);
            }
            return DP_CLI_ERROR;
        }
    }
    if (seen[OPT_HELP] || seen[OPT_VERSION]) {
        if (argc != 2) {
            (void)fail(error, error_size, "Use --help or --version alone.");
            return DP_CLI_ERROR;
        }
        return seen[OPT_HELP] ? DP_CLI_HELP : DP_CLI_VERSION;
    }
    if ((seen[OPT_READ] && seen[OPT_WRITE]) || (seen[OPT_CSV] && seen[OPT_JSON])) {
        (void)fail(error, error_size, "Conflicting workload or output flags.");
        return DP_CLI_ERROR;
    }
    /* Resolve overrides after parsing so --profile never erases earlier options. */
    parsed.pattern = profiles[parsed.profile_index].pattern;
    if (!seen[OPT_BLOCK]) {
        parsed.block_size = profiles[parsed.profile_index].block_size;
    }
    if (!seen[OPT_QUEUE]) {
        parsed.queue_depth = profiles[parsed.profile_index].queue_depth;
    }
    if (!seen[OPT_THREADS]) {
        parsed.threads = profiles[parsed.profile_index].threads;
    }
    parsed.run_read = !seen[OPT_WRITE];
    parsed.block_override = seen[OPT_BLOCK];
    parsed.queue_override = seen[OPT_QUEUE];
    parsed.run_write = !seen[OPT_READ];
    parsed.output = seen[OPT_CSV] ? DP_OUTPUT_CSV : (seen[OPT_JSON] ? DP_OUTPUT_JSON : DP_OUTPUT_TEXT);
    if (!dp_config_validate(&parsed, error, error_size)) {
        return DP_CLI_ERROR;
    }
    *config = parsed;
    return DP_CLI_RUN;
}

void dp_print_help(void)
{
    (void)puts(
        "DiskPulse " DP_VERSION " - Windows 11 x64 storage benchmark\n"
        "Usage: diskpulse [options]\n"
        "Phase 7: read-only logical scanning, query-only health, and T1 benchmarks.\n\n"
        "Integrity: --verify --drive LETTER --size SIZE --max-write SIZE --confirm-write\n"
        "      [--directory PATH] [--block-size SIZE] [--passes 1-8] [--seed UINT64]\n"
        "      [--write-through] [--rereads 0-2] [--max-rereads 0-32] [--no-health]\n"
        "      [--temperature-limit 30-85 [--temperature-interval 1-300]] [--json | --csv]\n"
        "Verify writes only fresh owned CREATE_NEW files on a fixed native NVMe/NTFS volume.\n"
        "The cumulative cap must cover size*passes; no write retries or raw-disk targets.\n"
        "The default directory is the explicitly selected drive root. Exit 7 means mismatch.\n\n"
        "Scan: --scan (--disk N | --drive LETTER) (--length SIZE [--offset SIZE] | --full)\n"
        "      --confirm-scan [--block-size SIZE] [--rate-limit SIZE] [--slow-ms N]\n"
        "      [--histogram-ms 1,10,100,1000] [--retries 0-2] [--subdivide]\n"
        "      [--max-extra-requests 0-4096] [--no-health] [--json | --csv]\n"
        "      [--max-consecutive-errors 1-1024] (default 16; initial reads only)\n"
        "      [--temperature-limit 30-85 [--temperature-interval 1-300]] (Celsius/seconds)\n"
        "Scans support native NVMe only, with GENERIC_READ and no automatic elevation.\n"
        "Temperature monitoring is opt-in; unavailable monitoring stops the scan.\n"
        "--no-health disables snapshots, not explicitly requested temperature monitoring.\n"
        "Rate limiting prepays every request including first/last; no writes, locks, or repairs.\n\n"
        "Health: --health (--drive LETTER | --disk N | --all-disks) [--json | --csv]\n"
        "Health rejects benchmark options, never creates test files, and needs no write confirmation.\n\n"
        "  --drive LETTER       A-Z, optionally followed by : or :\\ (default C)\n"
        "  --directory PATH     Existing local directory on that drive (no reparse points)\n"
        "  --size SIZE          Test file, 1 MiB-1 TiB (default 64M)\n"
        "  --duration SECONDS   Measurement, whole seconds 1-60 (default 1)\n"
        "  --warmup SECONDS     Warmup, whole seconds 0-30 (default 0)\n"
        "  --profile NAME       all, seq1m-q8t1, seq1m-q1t1 (default),\n"
        "                       rnd4k-q32t1, rnd4k-q1t1\n"
        "  --block-size SIZE    Power of two, 512 bytes-16 MiB; overrides profile\n"
        "  --queue-depth N      Outstanding IOCP requests, 1-128\n"
        "  --threads N          Must be 1\n"
        "  --repetitions N      Repetitions per profile/workload, 1-10 (default 1)\n"
        "  --sync               Use the synchronous QD1 reference engine\n"
        "  --read-only          Select read measurements (file preparation writes)\n"
        "  --write-only         Select write measurements (default: read and write)\n"
        "  --write-through      Request FILE_FLAG_WRITE_THROUGH\n"
        "  --write-budget SIZE  Total write cap including preparation/warmup (default 256M)\n"
        "  --confirm-writes     Authorize that budget, including read-only preparation\n"
        "  --require-complete   Return exit 6 for intentionally incomplete suites\n"
        "  --csv | --json       Machine-readable stdout; progress goes to stderr\n"
        "  --help               Show help; use alone\n"
        "  --version            Show version; use alone\n\n"
        "SIZE is an unsigned integer in bytes or with K/M/G/T, KB/MB/GB/TB,\n"
        "or KiB/MiB/GiB/TiB suffixes, all binary (powers of 1024).\n"
        "Raw devices, duplicate flags, and fractional values are rejected.\n"
        "File size must be a multiple of every selected block size. At most 128 requests\n"
        "and 256 MiB of I/O buffers are allowed. Profiles accept quoted display names.\n"
        "The directory defaults to the current directory on the selected drive,\n"
        "otherwise its user temporary directory if on that drive. No root fallback.\n"
        "Read-only tests write a fully initialized temporary file before measuring.\n"
        "No benchmark files are created without --confirm-writes.");
}

typedef struct benchmark_context {
    const dp_config *config;
    dp_cancel *cancel;
    dp_suite_report *report;
    volatile LONG io_finished;
    int exit_code;
} benchmark_context;

static dp_cancel console_cancel;

static BOOL WINAPI console_handler(DWORD event)
{
    if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT) {
        dp_cancel_request(&console_cancel);
        return TRUE;
    }
    return FALSE;
}

static DWORD WINAPI benchmark_worker(void *argument)
{
    benchmark_context *context = argument;
    FILE *progress = context->config->output == DP_OUTPUT_TEXT ? stdout : stderr;
    context->exit_code = dp_suite_execute(context->config, context->cancel, context->report, progress);
    (void)InterlockedExchange(&context->io_finished, 1);
    if (context->config->output == DP_OUTPUT_TEXT) {
        if (!dp_report_print(context->report, stdout)) { context->exit_code = DP_EXIT_IO; }
    } else {
        char *export_buffer = malloc(DP_EXPORT_CAPACITY);
        size_t length = 0;
        if (export_buffer == NULL || _setmode(_fileno(stdout), _O_BINARY) == -1 ||
                !dp_report_serialize(context->report, context->config->output,
                export_buffer, DP_EXPORT_CAPACITY, &length) || fwrite(export_buffer, 1, length, stdout) != length ||
                fflush(stdout) != 0) {
            (void)fprintf(stderr, "DiskPulse: export failed.\n");
            context->exit_code = DP_EXIT_IO;
        }
        free(export_buffer);
    }
    return 0;
}

int dp_benchmark_run(const dp_config *config)
{
    char error[256];
    benchmark_context context = {0};
    HANDLE worker;
    if (!dp_config_validate(config, error, sizeof(error))) {
        (void)fprintf(stderr, "DiskPulse: %s\n", error);
        return DP_EXIT_ARGUMENT;
    }
    context.report = calloc(1, sizeof(*context.report));
    if (context.report == NULL) { return DP_EXIT_IO; }
    if (!dp_suite_plan(config, context.report, error, sizeof(error))) {
        (void)fprintf(stderr, "DiskPulse: %s No benchmark file was created.\n", error);
        free(context.report);
        return DP_EXIT_UNAVAILABLE;
    }
    (void)fprintf(stderr, "Warning: this run can write up to %" PRIu64 " bytes; file preparation requires %" PRIu64
        " bytes, even with --read-only. Write-through: %s.\n", config->write_budget, config->file_size,
        config->write_through ? "on" : "off");
    if (fflush(stderr) != 0 || ferror(stderr)) { free(context.report); return DP_EXIT_IO; }
    if (!config->confirm_writes) {
        (void)fprintf(stderr, "Review the budget and supply --confirm-writes to authorize it. No benchmark file was created.\n");
        free(context.report);
        return DP_EXIT_CONFIRMATION;
    }
    console_cancel.requested = 0;
    /* Launchers can pass down CTRL+C-ignore state. Explicitly enable delivery
     * before registering our handler; a custom handler alone does not clear it. */
    if (!SetConsoleCtrlHandler(NULL, FALSE) || !SetConsoleCtrlHandler(console_handler, TRUE)) {
        (void)fprintf(stderr, "DiskPulse: cannot install cancellation handler; refusing to start.\n");
        free(context.report);
        return DP_EXIT_IO;
    }
    context.config = config;
    context.cancel = &console_cancel;
    context.exit_code = DP_EXIT_IO;
    worker = CreateThread(NULL, 0, benchmark_worker, &context, 0, NULL);
    if (worker == NULL) {
        (void)SetConsoleCtrlHandler(console_handler, FALSE);
        free(context.report);
        return DP_EXIT_IO;
    }
    /* Repeated cancellation closes the race between checking the token and
     * entering a blocking synchronous syscall. Never terminate the worker. */
    for (;;) {
        DWORD wait = WaitForSingleObject(worker, 20);
        if (wait == WAIT_OBJECT_0) {
            break;
        }
        if (wait == WAIT_FAILED) {
            dp_cancel_request(&console_cancel);
        }
        if (dp_cancelled(&console_cancel) && InterlockedCompareExchange(&context.io_finished, 0, 0) == 0) {
            (void)CancelSynchronousIo(worker);
        }
    }
    (void)CloseHandle(worker);
    (void)SetConsoleCtrlHandler(console_handler, FALSE);
    free(context.report);
    return context.exit_code;
}
