#include "scan.h"
#include "utils.h"
#include <string.h>

bool dp_scan_requested(int argc, const wchar_t *const argv[])
{
    if (argv == NULL || argc < 1 || argc > 64) { return false; }
    for (int index = 1; index < argc; ++index) {
        if (argv[index] != NULL && wcscmp(argv[index], L"--scan") == 0) { return true; }
    }
    return false;
}

static bool thresholds(const wchar_t *text, dp_scan_options *options)
{
    size_t count = 0;
    const wchar_t *start = text;
    for (;;) {
        wchar_t number[16]; size_t length = 0; uint64_t parsed;
        while (start[length] != L'\0' && start[length] != L',') { if (length == 15) { return false; } ++length; }
        if (count == DP_SCAN_MAX_THRESHOLDS || length == 0) { return false; }
        memcpy(number, start, length * sizeof(*number)); number[length] = L'\0';
        if (!dp_parse_u64(number, &parsed) || parsed == 0 || parsed > 60000 ||
            (count != 0 && parsed <= options->thresholds[count - 1])) { return false; }
        options->thresholds[count++] = (uint32_t)parsed;
        if (start[length] == L'\0') { break; }
        start += length + 1;
    }
    options->threshold_count = count;
    return true;
}

bool dp_scan_parse_cli(int argc, const wchar_t *const argv[], dp_scan_options *options, char *error, size_t size)
{
    static const wchar_t *names[] = {L"--scan",L"--disk",L"--drive",L"--offset",L"--length",L"--full",
        L"--block-size",L"--rate-limit",L"--confirm-scan",L"--json",L"--csv",L"--retries",L"--subdivide",
        L"--max-extra-requests",L"--slow-ms",L"--histogram-ms",L"--no-health",
        L"--temperature-limit",L"--temperature-interval",L"--max-consecutive-errors"};
    bool seen[20] = {false};
    dp_scan_options parsed = {0};
    parsed.block_size = (uint32_t)DP_MIB; parsed.slow_ms = 100; parsed.max_extra_requests = 256;
    parsed.max_consecutive_errors = DP_SCAN_DEFAULT_ERROR_LIMIT; parsed.temperature_interval = 10;
    parsed.threshold_count = 4; parsed.thresholds[0] = 1; parsed.thresholds[1] = 10;
    parsed.thresholds[2] = 100; parsed.thresholds[3] = 1000;
    if (error != NULL && size != 0) { error[0] = '\0'; }
    if (argc < 2 || argc > 64 || argv == NULL || options == NULL) { goto invalid; }
    for (int argument = 1; argument < argc; ++argument) {
        size_t option; const wchar_t *value = L""; uint64_t number = 0;
        if (argv[argument] == NULL) { goto invalid; }
        for (option = 0; option < 20; ++option) { if (wcscmp(argv[argument], names[option]) == 0) { break; } }
        if (option == 20 || seen[option]) { goto invalid; } seen[option] = true;
        if (option == 1 || option == 2 || option == 3 || option == 4 || option == 6 || option == 7 ||
            option == 11 || option == 13 || option == 14 || option == 15 || option >= 17) {
            if (++argument >= argc || argv[argument] == NULL || argv[argument][0] == L'\0') { goto invalid; }
            value = argv[argument];
        }
        switch (option) {
        case 1: if (!dp_parse_u64(value, &number) || number > 65535) { goto invalid; } parsed.disk = (uint32_t)number; break;
        case 2:
            parsed.drive = value[0];
            if (parsed.drive >= L'a' && parsed.drive <= L'z') { parsed.drive = (wchar_t)(parsed.drive - L'a' + L'A'); }
            if (parsed.drive < L'A' || parsed.drive > L'Z' || (wcslen(value) != 1 &&
                !(wcslen(value) == 2 && value[1] == L':') && !(wcslen(value) == 3 && value[1] == L':' && value[2] == L'\\'))) { goto invalid; }
            parsed.by_drive = true; break;
        case 3: if (!dp_parse_size(value, &parsed.offset) || parsed.offset > INT64_MAX) { goto invalid; } break;
        case 4: if (!dp_parse_size(value, &parsed.length) || parsed.length == 0 || parsed.length > INT64_MAX) { goto invalid; } break;
        case 5: parsed.full = true; break;
        case 6: if (!dp_parse_size(value, &number) || !dp_is_power_of_two(number) || number < 512 || number > 16 * DP_MIB) { goto invalid; } parsed.block_size = (uint32_t)number; break;
        case 7: if (!dp_parse_size(value, &parsed.rate_limit) || parsed.rate_limit < DP_MIB || parsed.rate_limit > 64 * DP_GIB) { goto invalid; } break;
        case 8: parsed.confirmed = true; break;
        case 9: parsed.output = DP_OUTPUT_JSON; break;
        case 10: parsed.output = DP_OUTPUT_CSV; break;
        case 11: if (!dp_parse_u64(value, &number) || number > 2) { goto invalid; } parsed.retries = (uint32_t)number; break;
        case 12: parsed.subdivide = true; break;
        case 13: if (!dp_parse_u64(value, &number) || number > 4096) { goto invalid; } parsed.max_extra_requests = (uint32_t)number; break;
        case 14: if (!dp_parse_u64(value, &number) || number == 0 || number > 60000) { goto invalid; } parsed.slow_ms = (uint32_t)number; break;
        case 15: if (!thresholds(value, &parsed)) { goto invalid; } break;
        case 16: parsed.no_health = true; break;
        case 17: if (!dp_parse_u64(value,&number) || number < 30 || number > 85) { goto invalid; } parsed.temperature_limit=(uint32_t)number; break;
        case 18: if (!dp_parse_u64(value,&number) || number < 1 || number > 300) { goto invalid; } parsed.temperature_interval=(uint32_t)number; break;
        case 19: if (!dp_parse_u64(value,&number) || number < 1 || number > DP_SCAN_MAX_ERROR_LIMIT) { goto invalid; } parsed.max_consecutive_errors=(uint32_t)number; break;
        default: break;
        }
    }
    if (!seen[0] || seen[1] == seen[2] || (seen[9] && seen[10]) || (seen[18] && !seen[17]) ||
        (parsed.full ? (seen[3] || seen[4]) : !seen[4])) { goto invalid; }
    *options = parsed; return true;
invalid:
    if (error != NULL && size != 0) {
        (void)snprintf(error, size, "Scan requires one --disk N or --drive LETTER, and --length SIZE (optional --offset) or --full. Use --confirm-scan to authorize reads. Duplicate, incompatible, or out-of-range options are rejected.");
    }
    return false;
}
