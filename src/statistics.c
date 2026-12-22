#include "statistics.h"
#include "utils.h"

#include <stdlib.h>
#include <string.h>

bool dp_statistics_init(dp_statistics *statistics, size_t capacity)
{
    uint64_t *samples;
    if (statistics == NULL || statistics->latency_ticks != NULL || capacity == 0 ||
        capacity > DP_STATISTICS_MAX_SAMPLES) {
        return false;
    }
    samples = calloc(capacity, sizeof(*samples));
    if (samples == NULL) {
        return false;
    }
    memset(statistics, 0, sizeof(*statistics));
    statistics->latency_ticks = samples;
    statistics->capacity = capacity;
    return true;
}

void dp_statistics_destroy(dp_statistics *statistics)
{
    if (statistics != NULL) {
        free(statistics->latency_ticks);
        memset(statistics, 0, sizeof(*statistics));
    }
}

void dp_statistics_reset(dp_statistics *statistics)
{
    if (statistics != NULL) {
        statistics->count = 0;
        statistics->total_bytes = 0;
        statistics->total_ticks = 0.0;
        statistics->sum_correction = 0.0;
        statistics->sorted = false;
    }
}

dp_statistics_status dp_statistics_record(dp_statistics *statistics,
                                          uint64_t bytes, uint64_t latency_ticks)
{
    uint64_t total_bytes;
    double adjusted;
    double next_sum;
    if (statistics == NULL || statistics->latency_ticks == NULL || bytes == 0 ||
        statistics->capacity == 0 || statistics->capacity > DP_STATISTICS_MAX_SAMPLES || statistics->count > statistics->capacity) {
        return DP_STATISTICS_INVALID;
    }
    if (statistics->count >= statistics->capacity) {
        return DP_STATISTICS_FULL;
    }
    if (!dp_u64_add(statistics->total_bytes, bytes, &total_bytes)) {
        return DP_STATISTICS_OVERFLOW;
    }
    statistics->latency_ticks[statistics->count++] = latency_ticks;
    statistics->total_bytes = total_bytes;
    /* Compensated summation limits rounding error in the mean. */
    adjusted = (double)latency_ticks - statistics->sum_correction;
    next_sum = statistics->total_ticks + adjusted;
    statistics->sum_correction = (next_sum - statistics->total_ticks) - adjusted;
    statistics->total_ticks = next_sum;
    statistics->sorted = false;
    return DP_STATISTICS_OK;
}

static int compare_ticks(const void *left, const void *right)
{
    uint64_t a = *(const uint64_t *)left;
    uint64_t b = *(const uint64_t *)right;
    /* Subtraction would overflow for large tick values. */
    return (a > b) - (a < b);
}

bool dp_statistics_percentile(dp_statistics *statistics, unsigned int permille,
                              uint64_t *latency_ticks)
{
    size_t rank;
    if (statistics == NULL || statistics->latency_ticks == NULL ||
        statistics->count == 0 || statistics->count > statistics->capacity ||
        statistics->capacity > DP_STATISTICS_MAX_SAMPLES ||
        latency_ticks == NULL || permille > 1000) {
        return false;
    }
    if (!statistics->sorted) {
        qsort(statistics->latency_ticks, statistics->count,
              sizeof(*statistics->latency_ticks), compare_ticks);
        statistics->sorted = true;
    }
    /* Bounded N makes this integer rank calculation exact and overflow safe. */
    rank = (statistics->count * permille + 999) / 1000;
    *latency_ticks = statistics->latency_ticks[rank == 0 ? 0 : rank - 1];
    return true;
}

bool dp_statistics_summarize(dp_statistics *statistics, uint64_t qpc_frequency,
                             uint64_t elapsed_ticks, dp_metrics *metrics)
{
    const unsigned int percentiles[] = {0, 500, 950, 990, 999, 1000};
    uint64_t ticks[6] = {0};
    size_t index;
    double microseconds_per_tick;
    dp_metrics result = {0};
    if (metrics == NULL || qpc_frequency == 0 || elapsed_ticks == 0) {
        return false;
    }
    for (index = 0; index < sizeof(ticks) / sizeof(ticks[0]); ++index) {
        if (!dp_statistics_percentile(statistics, percentiles[index], &ticks[index])) {
            return false;
        }
    }
    microseconds_per_tick = 1000000.0 / (double)qpc_frequency;
    result.total_bytes = statistics->total_bytes;
    result.completed_operations = (uint64_t)statistics->count;
    result.elapsed_seconds = (double)elapsed_ticks / (double)qpc_frequency;
    result.megabytes_per_second = (double)result.total_bytes / 1000000.0 / result.elapsed_seconds;
    result.mebibytes_per_second = (double)result.total_bytes / 1048576.0 / result.elapsed_seconds;
    result.iops = (double)result.completed_operations / result.elapsed_seconds;
    result.mean_latency_us = statistics->total_ticks / (double)statistics->count * microseconds_per_tick;
    result.min_latency_us = (double)ticks[0] * microseconds_per_tick;
    result.p50_latency_us = (double)ticks[1] * microseconds_per_tick;
    result.p95_latency_us = (double)ticks[2] * microseconds_per_tick;
    result.p99_latency_us = (double)ticks[3] * microseconds_per_tick;
    result.p999_latency_us = (double)ticks[4] * microseconds_per_tick;
    result.max_latency_us = (double)ticks[5] * microseconds_per_tick;
    *metrics = result;
    return true;
}
