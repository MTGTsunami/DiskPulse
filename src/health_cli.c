#include "health.h"
#include "utils.h"
#include <fcntl.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>

bool dp_health_requested(int argc, const wchar_t *const argv[])
{
    if (argv == NULL || argc < 1 || argc > 64) { return false; }
    for (int index = 1; index < argc; ++index) {
        if (argv[index] != NULL && wcscmp(argv[index], L"--health") == 0) { return true; }
    }
    return false;
}

bool dp_health_parse_cli(int argc, const wchar_t *const argv[], dp_health_options *options, char *error, size_t size)
{
    dp_health_options parsed = {0};
    bool mode = false, target = false, output = false;
    if (error != NULL && size != 0) { error[0] = '\0'; }
    if (argc < 2 || argc > 8 || argv == NULL || options == NULL) { goto invalid; }
    for (int index = 1; index < argc; ++index) {
        const wchar_t *argument = argv[index];
        if (argument == NULL) { goto invalid; }
        if (wcscmp(argument, L"--health") == 0) {
            if (mode) { goto invalid; } mode = true;
        } else if (wcscmp(argument, L"--all-disks") == 0) {
            if (target) { goto invalid; } target = true; parsed.all_disks = true;
        } else if (wcscmp(argument, L"--drive") == 0 || wcscmp(argument, L"--disk") == 0) {
            const wchar_t *value;
            if (target || ++index >= argc || argv[index] == NULL) { goto invalid; }
            value = argv[index]; target = true;
            if (wcscmp(argument, L"--drive") == 0) {
                wchar_t drive = value[0];
                if (drive >= L'a' && drive <= L'z') { drive = (wchar_t)(drive - L'a' + L'A'); }
                if (drive < L'A' || drive > L'Z' || (wcslen(value) != 1 &&
                    !(wcslen(value) == 2 && value[1] == L':') &&
                    !(wcslen(value) == 3 && value[1] == L':' && value[2] == L'\\'))) { goto invalid; }
                parsed.by_drive = true; parsed.drive = drive;
            } else {
                uint64_t disk;
                if (!dp_parse_u64(value, &disk) || disk > 65535) { goto invalid; }
                parsed.disk = (uint32_t)disk;
            }
        } else if (wcscmp(argument, L"--json") == 0 || wcscmp(argument, L"--csv") == 0) {
            if (output) { goto invalid; } output = true;
            parsed.output = wcscmp(argument, L"--json") == 0 ? DP_OUTPUT_JSON : DP_OUTPUT_CSV;
        } else { goto invalid; } /* No benchmark options, even --confirm-writes. */
    }
    if (!mode || !target) { goto invalid; }
    *options = parsed;
    return true;
invalid:
    if (error != NULL && size != 0) {
        (void)snprintf(error, size, "Health mode requires exactly one --drive LETTER, --disk 0-65535, or --all-disks; only --json/--csv may be added.");
    }
    return false;
}

int dp_health_run(const dp_health_options *options)
{
    dp_health_report *report = calloc(1, sizeof(*report));
    int result;
    if (report == NULL) { (void)fprintf(stderr, "DiskPulse: cannot allocate health report.\n"); return DP_EXIT_IO; }
    dp_health_collect(options, report);
    result = report->exit_code;
    if (options->output == DP_OUTPUT_TEXT) {
        if (!dp_health_print(report, stdout)) { result = DP_EXIT_IO; }
    } else {
        char *text = malloc(DP_HEALTH_EXPORT_CAPACITY);
        size_t length = 0;
        if (text == NULL || _setmode(_fileno(stdout), _O_BINARY) == -1 ||
            !dp_health_serialize(report, options->output, text, DP_HEALTH_EXPORT_CAPACITY, &length) ||
            fwrite(text, 1, length, stdout) != length || fflush(stdout) != 0) {
            (void)fprintf(stderr, "DiskPulse: health export failed.\n"); result = DP_EXIT_IO;
        }
        free(text);
    }
    free(report);
    return result;
}
