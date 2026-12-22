#ifndef DISKPULSE_STATISTICS_H
#define DISKPULSE_STATISTICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Exactly 8 MiB of samples at the maximum capacity; no reservoir sampling. */
#define DP_STATISTICS_MAX_SAMPLES ((size_t)1048576)

typedef enum dp_statistics_status {
    DP_STATISTICS_OK,
    DP_STATISTICS_FULL,
    DP_STATISTICS_OVERFLOW,
    DP_STATISTICS_INVALID
} dp_statistics_status;

typedef struct dp_statistics {
    uint64_t *latency_ticks;
    size_t count;
    size_t capacity;
    uint64_t total_bytes;
    double total_ticks;
    double sum_correction;
    bool sorted;
} dp_statistics;

typedef struct dp_metrics {
    uint64_t total_bytes;
    uint64_t completed_operations;
    double elapsed_seconds;
    double megabytes_per_second;
    double mebibytes_per_second;
    double iops;
    double mean_latency_us;
    double min_latency_us;
    double p50_latency_us;
    double p95_latency_us;
    double p99_latency_us;
    double p999_latency_us;
    double max_latency_us;
} dp_metrics;

/* Initialize a zero-initialized object; destroy before initializing it again.
 * Not thread safe: serialize completion accounting or use one owner. */
bool dp_statistics_init(dp_statistics *statistics, size_t capacity);
void dp_statistics_destroy(dp_statistics *statistics);
void dp_statistics_reset(dp_statistics *statistics);
/* Failure is atomic. FULL requires the caller to stop the measurement, not
 * silently drop samples. Reserve sample slots for outstanding I/O beforehand. */
dp_statistics_status dp_statistics_record(dp_statistics *statistics,
                                          uint64_t bytes, uint64_t latency_ticks);
/* Exact nearest rank: sorted[ceil(N * permille / 1000) - 1]; P0 = minimum.
 * Sorts the owned sample array in place. Units remain QPC ticks. */
bool dp_statistics_percentile(dp_statistics *statistics, unsigned int permille,
                              uint64_t *latency_ticks);
bool dp_statistics_summarize(dp_statistics *statistics, uint64_t qpc_frequency,
                             uint64_t elapsed_ticks, dp_metrics *metrics);

#endif
