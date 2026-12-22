#include "utils.h"
#include "test.h"

int main(void)
{
    uint64_t value = 99;
    const wchar_t *invalid[] = {
        L"", L"-1", L"+1", L" 1", L"1 ", L"1.5G", L"1GBx", L"1Ki",
        L"1BB", L"0x1000", L"18446744073709551616", L"18446744073709551615K",
        L"18014398509481984K", L"1e3", L"1\n", L"\uff11"
    };
    size_t index;
    CHECK(dp_u64_add(UINT64_MAX - 1, 1, &value) && value == UINT64_MAX);
    CHECK(!dp_u64_add(UINT64_MAX, 1, &value) && value == UINT64_MAX);
    CHECK(!dp_u64_add(1, 2, NULL));
    CHECK(dp_u64_multiply(UINT64_MAX, 1, &value) && value == UINT64_MAX);
    CHECK(!dp_u64_multiply(UINT64_MAX, 2, &value) && value == UINT64_MAX);
    CHECK(dp_u64_multiply(UINT64_MAX, 0, &value) && value == 0);
    CHECK(!dp_u64_multiply(1, 1, NULL));
    CHECK(dp_align_up(0, 4096, &value) && value == 0);
    CHECK(dp_align_up(1, 4096, &value) && value == 4096);
    CHECK(dp_align_up(4096, 4096, &value) && value == 4096);
    CHECK(dp_align_up(4097, 4096, &value) && value == 8192);
    CHECK(dp_align_up(13, 6, &value) && value == 18);
    CHECK(dp_align_up(UINT64_MAX, 1, &value) && value == UINT64_MAX);
    CHECK(!dp_align_up(UINT64_MAX, 4096, &value));
    CHECK(!dp_align_up(1, 0, &value));
    CHECK(!dp_align_up(1, 1, NULL));
    CHECK(dp_is_aligned(8192, 4096) && dp_is_aligned(0, 512));
    CHECK(!dp_is_aligned(513, 512) && !dp_is_aligned(0, 0));
    CHECK(dp_is_power_of_two(1) && dp_is_power_of_two(UINT64_C(1) << 63));
    CHECK(!dp_is_power_of_two(0) && !dp_is_power_of_two(3));
    CHECK(dp_alignment_lcm(512, 4096, &value) && value == 4096);
    CHECK(dp_alignment_lcm(6, 8, &value) && value == 24);
    CHECK(dp_alignment_lcm(UINT64_MAX, UINT64_MAX, &value) && value == UINT64_MAX);
    CHECK(!dp_alignment_lcm(UINT64_MAX, 2, &value));
    CHECK(!dp_alignment_lcm(0, 4096, &value));
    CHECK(!dp_alignment_lcm(512, 0, &value));
    CHECK(!dp_alignment_lcm(512, 4096, NULL));

    CHECK(dp_parse_u64(L"18446744073709551615", &value) && value == UINT64_MAX);
    CHECK(dp_parse_u64(L"0000", &value) && value == 0);
    CHECK(!dp_parse_u64(L"1K", &value));
    CHECK(!dp_parse_u64(NULL, &value) && !dp_parse_u64(L"1", NULL));
    CHECK(dp_parse_size(L"1", &value) && value == 1);
    CHECK(dp_parse_size(L"512B", &value) && value == 512);
    CHECK(dp_parse_size(L"4k", &value) && value == 4096);
    CHECK(dp_parse_size(L"4KiB", &value) && value == 4096);
    CHECK(dp_parse_size(L"16MB", &value) && value == UINT64_C(16777216));
    CHECK(dp_parse_size(L"1gIb", &value) && value == UINT64_C(1073741824));
    CHECK(dp_parse_size(L"1T", &value) && value == UINT64_C(1099511627776));
    CHECK(dp_parse_size(L"18014398509481983K", &value) && value == UINT64_MAX - 1023);
    CHECK(!dp_parse_size(NULL, &value) && !dp_parse_size(L"1", NULL));
    for (index = 0; index < sizeof(invalid) / sizeof(invalid[0]); ++index) {
        value = 42;
        CHECK(!dp_parse_size(invalid[index], &value) && value == 42);
    }
    return EXIT_SUCCESS;
}
