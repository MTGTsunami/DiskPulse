#include "benchmark.h"
#include "utils.h"
#include "test.h"

#include <string.h>

int main(void)
{
    dp_write_accounting writes = {0};
    dp_alignment alignment;
    dp_cancel cancel = {0};
    unsigned char first[513], second[513];
    uint64_t a = 0, b = 0, ticks;
    const wchar_t *invalid[] = {L"C:", L"C:relative", L"C:/temp", L"C:\\a\\..\\b",
        L"C:\\a\\.\\b", L"C:\\a ", L"C:\\a.\\b", L"C:\\a:b", L"C:\\a\\\\b",
        L"\\\\server\\share", L"\\\\?\\C:\\temp", L"C:\\a*", L"D:\\temp"};
    size_t index;
    CHECK(!dp_cancelled(&cancel));
    dp_cancel_request(&cancel);
    CHECK(dp_cancelled(&cancel) && !dp_cancelled(NULL));
    dp_cancel_request(NULL);
    writes.limit = 8192;
    CHECK(dp_write_reserve(&writes, 4096));
    CHECK(!dp_write_reserve(&writes, 4097) && writes.reserved == 4096);
    CHECK(dp_write_reserve(&writes, 4096) && writes.reserved == 8192);
    CHECK(!dp_write_reserve(&writes, 1) && writes.completed == 0);
    CHECK(!dp_write_reserve(&writes, 0) && !dp_write_reserve(NULL, 4096));
    writes.limit = UINT64_MAX;
    writes.reserved = UINT64_MAX - 1;
    CHECK(dp_write_reserve(&writes, 1) && !dp_write_reserve(&writes, 1));
    CHECK(dp_space_sufficient(DP_GIB + DP_MIB, 10 * DP_GIB, DP_MIB));
    CHECK(!dp_space_sufficient(DP_GIB + DP_MIB - 1, 10 * DP_GIB, DP_MIB));
    CHECK(dp_space_sufficient(5 * DP_GIB + DP_MIB, 100 * DP_GIB, DP_MIB));
    CHECK(!dp_space_sufficient(5 * DP_GIB + DP_MIB, 100 * DP_GIB + 1, DP_MIB));
    CHECK(!dp_space_sufficient(UINT64_MAX, UINT64_MAX, UINT64_MAX));
    CHECK(!dp_space_sufficient(1, 0, 0));
    CHECK(!dp_space_sufficient(20 * DP_GIB, 10 * DP_GIB, 0));
    CHECK(dp_alignment_resolve(512, 4096, 511, &alignment));
    CHECK(alignment.request_alignment == 4096 && alignment.buffer_alignment == 4096);
    CHECK(dp_io_request_valid(&alignment, 65536, 4096, 4096, 8192));
    CHECK(!dp_io_request_valid(&alignment, 65537, 4096, 4096, 8192));
    CHECK(!dp_io_request_valid(&alignment, 65536, 512, 4096, 8192));
    CHECK(!dp_io_request_valid(&alignment, 65536, 4096, 512, 8192));
    CHECK(!dp_io_request_valid(&alignment, 65536, 8192, 4096, 8192));
    CHECK(!dp_io_request_valid(&alignment, 65536, UINT64_MAX - 4095, 4096, UINT64_MAX));
    CHECK(!dp_io_request_valid(&alignment, 0, 0, 4096, 8192));
    CHECK(dp_alignment_resolve(4096, 4096, 65535, &alignment));
    CHECK(alignment.buffer_alignment == 65536);
    CHECK(!dp_alignment_resolve(0, 4096, 0, &alignment));
    CHECK(!dp_alignment_resolve(512, 0, 0, &alignment));
    CHECK(!dp_alignment_resolve(4096, 512, 0, &alignment));
    CHECK(!dp_alignment_resolve(512, 4096, 512, &alignment));
    CHECK(!dp_alignment_resolve(512, 4096, UINT32_MAX, &alignment));
    CHECK(dp_duration_ticks(10000000, 60, &ticks) && ticks == 600000000);
    CHECK(dp_duration_ticks(10000000, 0, &ticks) && ticks == 0);
    CHECK(!dp_duration_ticks(0, 1, &ticks));
    CHECK(!dp_duration_ticks(UINT64_MAX, 2, &ticks));
    CHECK(dp_io_completion_valid(true, 4096, 4096));
    CHECK(!dp_io_completion_valid(true, 4096, 512));
    CHECK(!dp_io_completion_valid(true, 4096, 0));
    CHECK(!dp_io_completion_valid(false, 4096, 4096));
    CHECK(!dp_io_completion_valid(true, 0, 0));
    dp_fill_data(first, sizeof(first), &a);
    dp_fill_data(second, sizeof(second), &b);
    CHECK(memcmp(first, second, sizeof(first)) == 0 && a == b);
    CHECK(memcmp(first, first + 8, 8) != 0);
    CHECK(dp_directory_syntax(L"C:\\", L'C'));
    CHECK(dp_directory_syntax(L"c:\\Users\\Name\\", L'C'));
    for (index = 0; index < sizeof(invalid) / sizeof(invalid[0]); ++index) {
        CHECK(!dp_directory_syntax(invalid[index], L'C'));
    }
    return EXIT_SUCCESS;
}
