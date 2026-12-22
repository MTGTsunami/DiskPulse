#include "io_engine.h"
#include "utils.h"
#include "test.h"

int main(void)
{
    dp_offsets sequential = {0};
    dp_offsets random_a = {0};
    dp_offsets random_b = {0};
    uint64_t offset;
    uint64_t other;
    uint64_t index;
    uint64_t seed = 0;
    unsigned int visited = 0;
    CHECK(dp_io_engine_available());
    CHECK(!dp_offsets_next(&sequential, &offset));
    CHECK(!dp_offsets_next(NULL, &offset));
    CHECK(!dp_offsets_init(NULL, 4096, 4096, 4096, DP_ACCESS_SEQUENTIAL, 0));
    CHECK(!dp_offsets_init(&sequential, 0, 4096, 512, DP_ACCESS_SEQUENTIAL, 0));
    CHECK(!dp_offsets_init(&sequential, 4096, 0, 512, DP_ACCESS_SEQUENTIAL, 0));
    CHECK(!dp_offsets_init(&sequential, 4096, 4096, 0, DP_ACCESS_SEQUENTIAL, 0));
    CHECK(!dp_offsets_init(&sequential, 8193, 4096, 512, DP_ACCESS_SEQUENTIAL, 0));
    CHECK(!dp_offsets_init(&sequential, 8192, 512, 4096, DP_ACCESS_SEQUENTIAL, 0));
    CHECK(!dp_offsets_init(&sequential, 4096, 4096, 512, (dp_access_pattern)99, 0));
    CHECK(dp_offsets_init(&sequential, 3 * 4096, 4096, 4096, DP_ACCESS_SEQUENTIAL, 0));
    CHECK(!dp_offsets_next(&sequential, NULL));
    for (index = 0; index < 30; ++index) {
        CHECK(dp_offsets_next(&sequential, &offset));
        CHECK(offset == (index % 3) * 4096);
    }
    CHECK(dp_offsets_init(&sequential, 4096, 4096, 512, DP_ACCESS_SEQUENTIAL, 0));
    for (index = 0; index < 5; ++index) {
        CHECK(dp_offsets_next(&sequential, &offset) && offset == 0);
    }
    CHECK(dp_random_next(&seed) == UINT64_C(0xe220a8397b1dcdaf));
    CHECK(dp_offsets_init(&random_a, 7 * 4096, 4096, 512, DP_ACCESS_RANDOM, 123));
    CHECK(dp_offsets_init(&random_b, 7 * 4096, 4096, 512, DP_ACCESS_RANDOM, 123));
    for (index = 0; index < 10000; ++index) {
        CHECK(dp_offsets_next(&random_a, &offset));
        CHECK(dp_offsets_next(&random_b, &other) && offset == other);
        CHECK(offset % 4096 == 0 && offset <= 6 * 4096);
        visited |= 1U << (unsigned int)(offset / 4096);
    }
    CHECK(visited == 127);
    CHECK(dp_offsets_init(&random_a, 4096, 4096, 4096, DP_ACCESS_RANDOM, 0));
    CHECK(dp_offsets_next(&random_a, &offset) && offset == 0);
    /* Very large bounds exercise unsigned rejection and overflow-safe offsets. */
    CHECK(dp_offsets_init(&random_a, UINT64_MAX, 1, 1, DP_ACCESS_RANDOM, UINT64_MAX));
    for (index = 0; index < 1000; ++index) {
        CHECK(dp_offsets_next(&random_a, &offset) && offset < UINT64_MAX);
    }
    CHECK(dp_offsets_init(&sequential, UINT64_MAX - 511, 512, 512, DP_ACCESS_SEQUENTIAL, 0));
    sequential.next_block = sequential.block_count - 1;
    CHECK(dp_offsets_next(&sequential, &offset) && offset == UINT64_MAX - 1023);
    CHECK(dp_offsets_next(&sequential, &offset) && offset == 0);
    CHECK(dp_offsets_init(&random_a, (UINT64_C(1) << 63) + 1, 1, 1, DP_ACCESS_RANDOM, 0));
    {
        /* Independent BigInt reference vectors: seven rejected candidates occur
         * among the first twelve SplitMix64 outputs for this non-power-of-two bound. */
        const uint64_t expected[] = {UINT64_C(0x6220a8397b1dcdae), UINT64_C(0x788bb8a8724c81eb),
            UINT64_C(0x4584133ac916ab3b), UINT64_C(0x73b8488c368cb0a5), UINT64_C(0x42d326e0055bdef5)};
        for (size_t sample = 0; sample < sizeof(expected) / sizeof(expected[0]); ++sample) {
            CHECK(dp_offsets_next(&random_a, &offset) && offset == expected[sample]);
        }
    }
    for (index = 0; index < 1000; ++index) {
        CHECK(dp_offsets_next(&random_a, &offset) && offset <= (UINT64_C(1) << 63));
    }
    return EXIT_SUCCESS;
}
