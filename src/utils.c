#include "utils.h"

#include <stddef.h>
#include <stdio.h>
#include <windows.h>
#include <io.h>

bool dp_u64_add(uint64_t a, uint64_t b, uint64_t *result)
{
    if (result == NULL || b > UINT64_MAX - a) {
        return false;
    }
    *result = a + b;
    return true;
}

bool dp_u64_multiply(uint64_t a, uint64_t b, uint64_t *result)
{
    if (result == NULL || (b != 0 && a > UINT64_MAX / b)) {
        return false;
    }
    *result = a * b;
    return true;
}

bool dp_align_up(uint64_t value, uint64_t alignment, uint64_t *result)
{
    uint64_t remainder;
    if (alignment == 0 || result == NULL) {
        return false;
    }
    remainder = value % alignment;
    return dp_u64_add(value, remainder == 0 ? 0 : alignment - remainder, result);
}

bool dp_is_aligned(uint64_t value, uint64_t alignment)
{
    return alignment != 0 && value % alignment == 0;
}

bool dp_is_power_of_two(uint64_t value)
{
    return value != 0 && (value & (value - 1)) == 0;
}

bool dp_alignment_lcm(uint64_t a, uint64_t b, uint64_t *result)
{
    uint64_t x = a;
    uint64_t y = b;
    if (a == 0 || b == 0 || result == NULL) {
        return false;
    }
    while (y != 0) {
        uint64_t remainder = x % y;
        x = y;
        y = remainder;
    }
    return dp_u64_multiply(a / x, b, result);
}

static bool parse_digits(const wchar_t *text, const wchar_t **end, uint64_t *value)
{
    uint64_t parsed = 0;
    const wchar_t *cursor = text;
    if (cursor == NULL || *cursor < L'0' || *cursor > L'9') {
        return false;
    }
    while (*cursor >= L'0' && *cursor <= L'9') {
        uint64_t digit = (uint64_t)(*cursor - L'0');
        if (!dp_u64_multiply(parsed, 10, &parsed) || !dp_u64_add(parsed, digit, &parsed)) {
            return false;
        }
        ++cursor;
    }
    *end = cursor;
    *value = parsed;
    return true;
}

bool dp_parse_u64(const wchar_t *text, uint64_t *result)
{
    const wchar_t *end;
    uint64_t value;
    if (result == NULL || !parse_digits(text, &end, &value) || *end != L'\0') {
        return false;
    }
    *result = value;
    return true;
}

bool dp_parse_size(const wchar_t *text, uint64_t *result)
{
    const wchar_t *end;
    uint64_t value;
    uint64_t multiplier;
    if (result == NULL || !parse_digits(text, &end, &value)) {
        return false;
    }
    switch (*end) {
    case L'\0': multiplier = 1; break;
    case L'B': case L'b': multiplier = 1; ++end; break;
    case L'K': case L'k': multiplier = UINT64_C(1024); ++end; break;
    case L'M': case L'm': multiplier = UINT64_C(1048576); ++end; break;
    case L'G': case L'g': multiplier = UINT64_C(1073741824); ++end; break;
    case L'T': case L't': multiplier = UINT64_C(1099511627776); ++end; break;
    default: return false;
    }
    if (multiplier != 1 && *end != L'\0') {
        /* Accept K, KB and KiB (and the analogous M/G/T suffixes). */
        if (*end == L'i' || *end == L'I') {
            ++end;
        }
        if (*end != L'b' && *end != L'B') {
            return false;
        }
        ++end;
    }
    return *end == L'\0' && dp_u64_multiply(value, multiplier, result);
}

uint64_t dp_random_next(uint64_t *state)
{
    uint64_t value;
    *state += UINT64_C(0x9e3779b97f4a7c15);
    value = *state;
    value = (value ^ (value >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    value = (value ^ (value >> 27)) * UINT64_C(0x94d049bb133111eb);
    return value ^ (value >> 31);
}

bool dp_directory_syntax(const wchar_t *path, wchar_t drive)
{
    size_t length;
    size_t start = 3;
    size_t index;
    wchar_t letter;
    if (path == NULL || (length = wcslen(path)) < 3 || length > 240) {
        return false;
    }
    letter = path[0];
    if (letter >= L'a' && letter <= L'z') {
        letter = (wchar_t)(letter - L'a' + L'A');
    }
    if (letter != drive || path[1] != L':' || path[2] != L'\\') {
        return false;
    }
    for (index = 3; index <= length; ++index) {
        wchar_t ch = path[index];
        if (ch == L'\\' || ch == L'\0') {
            if (index == start) {
                return ch == L'\0'; /* A single trailing separator is allowed. */
            }
            if (path[index - 1] == L'.' || path[index - 1] == L' ') {
                return false;
            }
            start = index + 1;
        } else if (ch < 32 || ch == L':' || ch == L'/' || ch == L'"' ||
                   ch == L'<' || ch == L'>' || ch == L'|' || ch == L'?' || ch == L'*') {
            return false;
        }
    }
    return true;
}

bool dp_fprint_path(FILE *stream, const char *label, const wchar_t *path)
{
    DWORD mode;
    HANDLE output = (HANDLE)_get_osfhandle(_fileno(stream));
    if (fprintf(stream, "%s", label) < 0 || fflush(stream) != 0) { return false; }
    if (GetConsoleMode(output, &mode)) {
        DWORD written;
        size_t offset = 0, length = wcslen(path);
        while (offset < length) {
            if (!WriteConsoleW(output, path + offset, (DWORD)(length - offset), &written, NULL) || written == 0) { return false; }
            offset += written;
        }
    } else {
        char utf8[4096];
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path, -1, utf8,
                                (int)sizeof(utf8), NULL, NULL) == 0 || fprintf(stream, "%s", utf8) < 0) { return false; }
    }
    return fputc('\n', stream) != EOF && fflush(stream) == 0 && ferror(stream) == 0;
}

void dp_print_path(const char *label, const wchar_t *path)
{
    (void)dp_fprint_path(stdout, label, path);
}
