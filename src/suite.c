#include "suite.h"
#include "utils.h"

#include <inttypes.h>
#include <string.h>
#include <float.h>

static bool reject(char *error, size_t size, const char *message)
{
    if (error != NULL && size != 0) { (void)snprintf(error, size, "%s", message); }
    return false;
}

bool dp_suite_plan(const dp_config *config, dp_suite_report *report, char *error, size_t size)
{
    const dp_profile *profiles = dp_profiles(NULL);
    size_t first, last;
    if (report == NULL) { return false; }
    memset(report, 0, sizeof(*report));
    if (!dp_config_validate(config, error, size)) { return false; }
    report->config = *config;
    report->writes.limit = config->write_budget;
    if (config->threads != 1) { return reject(error, size, "Only T1 is supported."); }
    first = config->all_profiles ? 0 : config->profile_index;
    last = config->all_profiles ? 4 : first + 1;
    /* Stable order: profile, repetition, read then write. This makes any budget
     * bias explicit and reproducible; no hidden budget reset at a boundary. */
    for (size_t profile = first; profile < last; ++profile) {
        dp_config selected = *config;
        selected.profile_index = profile;
        selected.pattern = profiles[profile].pattern;
        if (config->all_profiles && !config->block_override) { selected.block_size = profiles[profile].block_size; }
        if (config->all_profiles && !config->queue_override) { selected.queue_depth = profiles[profile].queue_depth; }
        if (!dp_config_validate(&selected, error, size)) { return false; }
        if (selected.synchronous && selected.queue_depth != 1) {
            return reject(error, size, "The synchronous reference requires QD1 for every selected profile; use --queue-depth 1.");
        }
        for (uint32_t repetition = 1; repetition <= config->repetitions; ++repetition) {
            for (unsigned int workload = 0; workload < 2; ++workload) {
                dp_run_result *row;
                if ((workload == 0 && !config->run_read) || (workload == 1 && !config->run_write)) { continue; }
                if (report->result_count == DP_MAX_RESULTS) { return reject(error, size, "Too many results."); }
                row = &report->results[report->result_count++];
                row->profile_index = profile;
                row->repetition = repetition;
                row->write = workload == 1;
                row->block_size = selected.block_size;
                row->queue_depth = selected.queue_depth;
                row->status = DP_RUN_SKIPPED_ERROR;
            }
        }
    }
    return true;
}

const char *dp_run_status_name(dp_run_status status)
{
    switch (status) {
    case DP_RUN_COMPLETE: return "complete";
    case DP_RUN_LIMITED_BUDGET: return "incomplete_budget";
    case DP_RUN_LIMITED_SAMPLES: return "incomplete_sample_limit";
    case DP_RUN_SKIPPED_BUDGET: return "skipped_budget";
    case DP_RUN_CANCELLED: return "cancelled";
    case DP_RUN_ERROR: return "error";
    default: return "skipped_error";
    }
}

dp_run_status dp_measurement_status(const dp_phase_result *result)
{
    switch (result->stop) {
    case DP_STOP_DURATION:
        return result->has_metrics && result->metrics.completed_operations != 0 && result->metrics.elapsed_seconds > 0
            ? DP_RUN_COMPLETE : DP_RUN_ERROR;
    case DP_STOP_BUDGET: return DP_RUN_LIMITED_BUDGET;
    case DP_STOP_SAMPLES: return DP_RUN_LIMITED_SAMPLES;
    case DP_STOP_CANCELLED: return DP_RUN_CANCELLED;
    default: return DP_RUN_ERROR;
    }
}

bool dp_suite_aggregate(dp_suite_report *report)
{
    if (report == NULL) { return false; }
    memset(report->aggregates, 0, sizeof(report->aggregates));
    report->aggregate_count = 0;
    if (report->result_count > DP_MAX_RESULTS) { report->complete = false; return false; }
    report->complete = report->result_count != 0;
    for (size_t index = 0; index < report->result_count; ++index) {
        const dp_run_result *row = &report->results[index];
        dp_aggregate *aggregate = NULL;
        const dp_metrics *metrics = &row->measurement.metrics;
        if (row->profile_index >= 4) { report->complete = false; return false; }
        for (size_t group = 0; group < report->aggregate_count; ++group) {
            if (report->aggregates[group].profile_index == row->profile_index &&
                report->aggregates[group].write == row->write) { aggregate = &report->aggregates[group]; break; }
        }
        if (aggregate == NULL) {
            if (report->aggregate_count == DP_MAX_AGGREGATES) { report->complete = false; return false; }
            aggregate = &report->aggregates[report->aggregate_count++];
            aggregate->profile_index = row->profile_index;
            aggregate->write = row->write;
        }
        ++aggregate->planned;
        if (row->status != DP_RUN_COMPLETE || dp_measurement_status(&row->measurement) != DP_RUN_COMPLETE) { report->complete = false; }
        /* Limited and failed repetitions stay visible but cannot inflate a
         * duration-complete aggregate. Percentiles are never averaged/pool-labelled. */
        if (row->status != DP_RUN_COMPLETE || !row->measurement.has_metrics ||
            row->measurement.stop != DP_STOP_DURATION) { continue; }
        if (aggregate->included == 0 || metrics->min_latency_us < aggregate->metrics.min_latency_us) {
            aggregate->metrics.min_latency_us = metrics->min_latency_us;
        }
        if (metrics->max_latency_us > aggregate->metrics.max_latency_us) { aggregate->metrics.max_latency_us = metrics->max_latency_us; }
        if (metrics->completed_operations == 0 || !(metrics->elapsed_seconds > 0 && metrics->elapsed_seconds <= DBL_MAX) ||
            !(metrics->mean_latency_us >= 0 && metrics->mean_latency_us <= DBL_MAX / (double)metrics->completed_operations) ||
            !dp_u64_add(aggregate->metrics.total_bytes, metrics->total_bytes, &aggregate->metrics.total_bytes) ||
            !dp_u64_add(aggregate->metrics.completed_operations, metrics->completed_operations, &aggregate->metrics.completed_operations) ||
            aggregate->metrics.elapsed_seconds > DBL_MAX - metrics->elapsed_seconds ||
            aggregate->metrics.mean_latency_us > DBL_MAX - metrics->mean_latency_us * (double)metrics->completed_operations) {
            report->complete = false; return false;
        }
        aggregate->metrics.elapsed_seconds += metrics->elapsed_seconds;
        aggregate->metrics.mean_latency_us += metrics->mean_latency_us * (double)metrics->completed_operations;
        ++aggregate->included;
    }
    for (size_t index = 0; index < report->aggregate_count; ++index) {
        dp_metrics *metrics = &report->aggregates[index].metrics;
        if (metrics->completed_operations == 0 || metrics->elapsed_seconds <= 0) { continue; }
        metrics->mean_latency_us /= (double)metrics->completed_operations;
        metrics->megabytes_per_second = (double)metrics->total_bytes / 1000000.0 / metrics->elapsed_seconds;
        metrics->mebibytes_per_second = (double)metrics->total_bytes / 1048576.0 / metrics->elapsed_seconds;
        metrics->iops = (double)metrics->completed_operations / metrics->elapsed_seconds;
    }
    return true;
}

int dp_suite_finalize(dp_suite_report *report)
{
    if (!dp_suite_aggregate(report)) { report->exit_code = DP_EXIT_IO; }
    if (report->exit_code != DP_EXIT_OK) { report->complete = false; }
    if (report->exit_code == DP_EXIT_OK && !report->complete && report->config.require_complete) {
        report->exit_code = DP_EXIT_INCOMPLETE;
    }
    return report->exit_code;
}

const char *dp_suite_outcome(const dp_suite_report *report)
{
    if (report->exit_code == DP_EXIT_CANCELLED) { return "cancelled"; }
    if (report->exit_code != DP_EXIT_OK && report->exit_code != DP_EXIT_INCOMPLETE) { return "failed"; }
    return report->complete ? "complete" : "incomplete";
}

static bool phase(dp_io_session *session, bool write, uint32_t seconds, bool measure,
                    dp_phase_result *result, char *error, size_t size)
{
    return session->asynchronous ? dp_io_async_phase(session, write, seconds, measure, result, error, size)
        : dp_io_phase(session, write, seconds, measure, result, error, size);
}

static void diagnostic(FILE *stream, const dp_run_result *row, bool asynchronous)
{
    const dp_phase_result *result = &row->measurement;
    if (stream == NULL) { return; }
    (void)fprintf(stream, "%ls rep %u %s: %s", dp_profiles(NULL)[row->profile_index].label,
        row->repetition, row->write ? "Write" : "Read", dp_run_status_name(row->status));
    if (row->measurement_attempted) { (void)fprintf(stream, "; stopped by %s", dp_stop_name(result->stop)); }
    (void)fputc('\n', stream);
    if (row->warmup_attempted) {
        (void)fprintf(stream, "  Warm-up: %s; excluded from measurement", dp_stop_name(row->warmup.stop));
        if (asynchronous) {
            (void)fprintf(stream, "; submitted %" PRIu64 "; completions %" PRIu64 "; drained: %s",
                row->warmup.submitted, row->warmup.completion_packets, row->warmup.drained ? "yes" : "no");
        }
        (void)fputc('\n', stream);
    }
    if (asynchronous && row->measurement_attempted) {
        (void)fprintf(stream, "  IOCP: submitted %" PRIu64 "; completions %" PRIu64
            "; immediate %" PRIu64 "; pending %" PRIu64 "; rejected %" PRIu64
            "; failed %" PRIu64 "; fallback completions %" PRIu64 "; cancelled %" PRIu64 "; after deadline %" PRIu64
            "; peak outstanding %" PRIu64 "; drained: %s\n", result->submitted,
            result->completion_packets, result->immediate_successes, result->pending_returns,
            result->rejected_submissions, result->failed_completions, result->fallback_completions, result->cancelled_operations,
            result->late_completions, result->peak_outstanding, result->drained ? "yes" : "no");
    }
}

int dp_suite_execute(const dp_config *config, dp_cancel *cancel, dp_suite_report *report, FILE *progress)
{
    dp_io_session session = {0};
    dp_config preparation;
    char error[256] = {0}, cleanup_error[256] = {0};
    bool ok;
    if (report == NULL) { return DP_EXIT_ARGUMENT; }
    if (!dp_suite_plan(config, report, error, sizeof(error))) {
        (void)snprintf(report->error, sizeof(report->error), "%s", error);
        report->exit_code = DP_EXIT_ARGUMENT;
        return report->exit_code;
    }
    preparation = *config;
    preparation.profile_index = report->results[0].profile_index;
    preparation.pattern = dp_profiles(NULL)[preparation.profile_index].pattern;
    preparation.queue_depth = report->results[0].queue_depth;
    preparation.block_size = 0;
    for (size_t index = 0; index < report->result_count; ++index) {
        if (report->results[index].block_size > preparation.block_size) { preparation.block_size = report->results[index].block_size; }
    }
    ok = dp_io_open(&session, &preparation, cancel, error, sizeof(error));
    report->file_created = session.created;
    if (progress != NULL && session.created) {
        if (!dp_fprint_path(progress, "Temporary file: ", session.absolute_path[0] != L'\0' ? session.absolute_path : session.path)) {
            ok = reject(error, sizeof(error), "Cannot write safety diagnostics.");
        }
        (void)fprintf(progress, "Creation mode: CREATE_NEW; delete-on-close: enabled (FILE_FLAG_DELETE_ON_CLOSE).\n");
    }
    if (ok) {
        report->target_verified = true;
        report->qpc_frequency = session.qpc_frequency;
        (void)dp_disk_info_query_volume(config->drive, session.volume, &report->device);
        report->device.logical_sector_size = session.alignment.logical_sector;
        report->device.physical_sector_size = session.alignment.physical_sector;
        report->device.alignment_available = true;
        for (size_t index = 0; index < report->result_count; ++index) {
            if (!dp_is_aligned(report->results[index].block_size, session.alignment.request_alignment)) {
                ok = reject(error, sizeof(error), "A selected profile does not satisfy device alignment.");
                break;
            }
        }
        if (progress != NULL && !dp_fprint_path(progress, "Verified target volume: ", session.volume)) {
            ok = reject(error, sizeof(error), "Cannot write target diagnostics.");
        }
        if (ok) { ok = dp_io_prepare(&session, error, sizeof(error)); }
        if (ok && progress != NULL) {
            (void)fprintf(progress, "Preparation completed: %" PRIu64 " bytes written.\n", session.writes.preparation);
            (void)fflush(progress);
        }
    }
    for (size_t index = 0; index < report->result_count; ++index) {
        dp_run_result *row = &report->results[index];
        uint64_t before_written = session.writes.completed, before_reserved = session.writes.reserved;
        if (dp_cancelled(cancel)) { row->status = DP_RUN_CANCELLED; diagnostic(progress, row, !config->synchronous); continue; }
        if (!ok) { diagnostic(progress, row, !config->synchronous); continue; }
        session.block_size = row->block_size;
        session.queue_depth = row->queue_depth;
        session.pattern = dp_profiles(NULL)[row->profile_index].pattern;
        if (row->write && row->block_size > session.writes.limit - session.writes.reserved) {
            row->status = DP_RUN_SKIPPED_BUDGET;
        } else {
            if (config->warmup_seconds != 0) {
                row->warmup_attempted = true;
                ok = phase(&session, row->write, config->warmup_seconds, false, &row->warmup, error, sizeof(error));
            }
            if (!ok) { row->status = dp_cancelled(cancel) ? DP_RUN_CANCELLED : DP_RUN_ERROR; }
            else if (dp_cancelled(cancel)) { row->status = DP_RUN_CANCELLED; }
            else if (row->write && row->block_size > session.writes.limit - session.writes.reserved) {
                row->status = DP_RUN_SKIPPED_BUDGET;
            } else {
                row->measurement_attempted = true;
                ok = phase(&session, row->write, config->duration_seconds, true, &row->measurement, error, sizeof(error));
                if (!ok) { row->status = dp_cancelled(cancel) ? DP_RUN_CANCELLED : DP_RUN_ERROR; }
                else {
                    row->status = dp_measurement_status(&row->measurement);
                    if (row->status == DP_RUN_ERROR) { ok = reject(error, sizeof(error), "Measurement did not produce valid completed requests."); }
                }
            }
        }
        row->written_bytes = session.writes.completed - before_written;
        row->reserved_bytes = session.writes.reserved - before_reserved;
        diagnostic(progress, row, !config->synchronous);
    }
    report->exit_code = dp_cancelled(cancel) ? DP_EXIT_CANCELLED : (ok ? DP_EXIT_OK : DP_EXIT_IO);
    if (!ok) { (void)snprintf(report->error, sizeof(report->error), "%s", error); }
    if (!dp_io_close(&session, cleanup_error, sizeof(cleanup_error))) {
        (void)snprintf(report->error, sizeof(report->error), "%s", cleanup_error);
        report->exit_code = DP_EXIT_IO;
        if (progress != NULL) { dp_fprint_path(progress, "Cleanup unverified for: ", session.path); }
    }
    report->cleanup_verified = session.cleanup_verified;
    report->writes = session.writes;
    report->writes.limit = config->write_budget;
    (void)dp_suite_finalize(report);
    if (progress != NULL) {
        (void)fprintf(progress, "Cleanup: %s\n", session.cleanup_verified ? "verified; temporary file no longer exists."
            : (session.created ? "unverified" : "no temporary file was created."));
        (void)fprintf(progress, "Writes completed: %" PRIu64 " bytes (preparation %" PRIu64
            ", warm-up %" PRIu64 ", measurement %" PRIu64 "); reserved: %" PRIu64 "; budget: %" PRIu64 "\n",
            report->writes.completed, report->writes.preparation, report->writes.warmup,
            report->writes.measurement, report->writes.reserved, report->writes.limit);
        if (report->error[0] != '\0') { (void)fprintf(progress, "DiskPulse: %s\n", report->error); }
        if (fflush(progress) != 0 || ferror(progress)) { report->exit_code = DP_EXIT_IO; report->complete = false; }
    }
    return report->exit_code;
}
