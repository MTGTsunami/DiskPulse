#include "statistics.h"
#include "test.h"

#include <math.h>

static bool near(double actual, double expected)
{
    return fabs(actual - expected) <= 1e-9 * fmax(1.0, fabs(expected));
}

int main(void)
{
    dp_statistics statistics = {0};
    dp_metrics metrics = {0};
    uint64_t ticks = 123;
    uint64_t index;
    CHECK(!dp_statistics_init(NULL, 1));
    CHECK(!dp_statistics_init(&statistics, 0));
    CHECK(!dp_statistics_init(&statistics, DP_STATISTICS_MAX_SAMPLES + 1));
    CHECK(dp_statistics_init(&statistics, 1000));
    CHECK(!dp_statistics_init(&statistics, 1));
    CHECK(!dp_statistics_percentile(&statistics, 500, &ticks));
    CHECK(ticks == 123);
    CHECK(!dp_statistics_summarize(&statistics, 1000000, 1000000, &metrics));
    CHECK(dp_statistics_record(&statistics, 0, 1) == DP_STATISTICS_INVALID);
    CHECK(dp_statistics_record(NULL, 1, 1) == DP_STATISTICS_INVALID);

    /* Descending data exercises sorting and exact nearest rank at all tails. */
    for (index = 1000; index != 0; --index) {
        CHECK(dp_statistics_record(&statistics, 4096, index) == DP_STATISTICS_OK);
    }
    CHECK(dp_statistics_record(&statistics, 4096, 5000) == DP_STATISTICS_FULL);
    CHECK(statistics.count == 1000 && statistics.total_bytes == UINT64_C(4096000));
    CHECK(!dp_statistics_percentile(&statistics, 1001, &ticks));
    CHECK(!dp_statistics_percentile(&statistics, 500, NULL));
    CHECK(!dp_statistics_summarize(&statistics, 0, 1, &metrics));
    CHECK(!dp_statistics_summarize(&statistics, 1, 0, &metrics));
    CHECK(!dp_statistics_summarize(&statistics, 1, 1, NULL));
    CHECK(dp_statistics_summarize(&statistics, 1000000, 2000000, &metrics));
    CHECK(metrics.total_bytes == UINT64_C(4096000) && metrics.completed_operations == 1000);
    CHECK(near(metrics.elapsed_seconds, 2));
    CHECK(near(metrics.megabytes_per_second, 2.048));
    CHECK(near(metrics.mebibytes_per_second, 1.953125));
    CHECK(near(metrics.iops, 500));
    CHECK(near(metrics.mean_latency_us, 500.5));
    CHECK(near(metrics.min_latency_us, 1));
    CHECK(near(metrics.p50_latency_us, 500));
    CHECK(near(metrics.p95_latency_us, 950));
    CHECK(near(metrics.p99_latency_us, 990));
    CHECK(near(metrics.p999_latency_us, 999));
    CHECK(near(metrics.max_latency_us, 1000));

    dp_statistics_reset(&statistics);
    CHECK(statistics.count == 0 && statistics.total_bytes == 0);
    CHECK(statistics.capacity == 1000 && statistics.latency_ticks != NULL);
    CHECK(dp_statistics_record(&statistics, 1, 30) == DP_STATISTICS_OK);
    CHECK(dp_statistics_record(&statistics, 1, 10) == DP_STATISTICS_OK);
    CHECK(dp_statistics_record(&statistics, 1, 20) == DP_STATISTICS_OK);
    CHECK(dp_statistics_percentile(&statistics, 500, &ticks) && ticks == 20);
    /* Appending after a snapshot invalidates sorted order; ties are retained. */
    CHECK(dp_statistics_record(&statistics, 1, 10) == DP_STATISTICS_OK);
    CHECK(dp_statistics_percentile(&statistics, 500, &ticks) && ticks == 10);
    CHECK(dp_statistics_percentile(&statistics, 999, &ticks) && ticks == 30);
    CHECK(dp_statistics_summarize(&statistics, 10000000, 5000000, &metrics));
    CHECK(near(metrics.mean_latency_us, 1.75) && near(metrics.iops, 8));

    dp_statistics_reset(&statistics);
    CHECK(dp_statistics_record(&statistics, UINT64_MAX, UINT64_MAX) == DP_STATISTICS_OK);
    CHECK(dp_statistics_record(&statistics, 1, 0) == DP_STATISTICS_OVERFLOW);
    CHECK(statistics.count == 1 && statistics.total_bytes == UINT64_MAX);
    CHECK(dp_statistics_percentile(&statistics, 500, &ticks) && ticks == UINT64_MAX);
    dp_statistics_reset(&statistics);
    CHECK(dp_statistics_record(&statistics, 1, UINT64_MAX) == DP_STATISTICS_OK);
    CHECK(dp_statistics_record(&statistics, 1, 0) == DP_STATISTICS_OK);
    CHECK(dp_statistics_percentile(&statistics, 0, &ticks) && ticks == 0);
    CHECK(dp_statistics_percentile(&statistics, 1000, &ticks) && ticks == UINT64_MAX);
    dp_statistics_reset(&statistics);
    CHECK(dp_statistics_record(&statistics, 1, 0) == DP_STATISTICS_OK);
    CHECK(dp_statistics_summarize(&statistics, 1, 1, &metrics));
    CHECK(metrics.min_latency_us == 0 && metrics.p999_latency_us == 0);
    dp_statistics_destroy(&statistics);
    dp_statistics_destroy(&statistics);
    dp_statistics_destroy(NULL);
    dp_statistics_reset(NULL);
    CHECK(statistics.latency_ticks == NULL && statistics.capacity == 0);
    CHECK(dp_statistics_record(&statistics, 1, 1) == DP_STATISTICS_INVALID);

    /* Exercise the actual upper memory bound and rank arithmetic, not a mock. */
    CHECK(dp_statistics_init(&statistics, DP_STATISTICS_MAX_SAMPLES));
    for (index = 0; index < DP_STATISTICS_MAX_SAMPLES; ++index) {
        CHECK(dp_statistics_record(&statistics, 1, index) == DP_STATISTICS_OK);
    }
    CHECK(dp_statistics_record(&statistics, 1, 1) == DP_STATISTICS_FULL);
    CHECK(dp_statistics_percentile(&statistics, 999, &ticks) && ticks == UINT64_C(1047527));
    dp_statistics_destroy(&statistics);
    return EXIT_SUCCESS;
}
