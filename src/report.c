#include "report.h"

#include <float.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

static const char *limitations = "T1; application-observed latency; deadline tails included; preparation/warmup/flush excluded; "
    "device caches and repeated data affect results; logical write bytes exclude metadata and NAND amplification; "
    "unknown device fields are null; aggregates include duration-complete repetitions only; aggregate percentiles are not pooled.";

typedef struct writer {
    char *buffer;
    size_t capacity, used;
    bool failed, json;
    bool first[8];
    size_t depth;
    const char *type, *profile, *workload;
    uint32_t repetition;
    size_t item;
} writer;

static void put(writer *out, const char *format, ...)
{
    va_list arguments;
    int length;
    if (out->failed) { return; }
    va_start(arguments, format);
    length = vsnprintf(out->buffer + out->used, out->capacity - out->used, format, arguments);
    va_end(arguments);
    if (length < 0 || (size_t)length >= out->capacity - out->used) { out->failed = true; return; }
    out->used += (size_t)length;
}

static void quoted(writer *out, const char *value, bool text_cell)
{
    put(out, "\"");
    const char *first = value;
    while (*first == ' ') { ++first; }
    if (!out->json && text_cell && *first != '\0' && strchr("=+-@\t\r\n", *first) != NULL) {
        put(out, "'"); /* Spreadsheet formula hardening; JSON keeps the exact value. */
    }
    for (const unsigned char *ch = (const unsigned char *)value; *ch != 0; ++ch) {
        if (out->json) {
            if (*ch == '"' || *ch == '\\') { put(out, "\\%c", (int)*ch); }
            else if (*ch < 32) { put(out, "\\u%04x", (unsigned int)*ch); }
            else { put(out, "%c", (int)*ch); }
        } else {
            if (*ch == '"') { put(out, "\""); }
            put(out, "%c", (int)*ch);
        }
    }
    put(out, "\"");
}

static void prefix(writer *out, const char *key)
{
    if (out->depth != 0) {
        if (!out->first[out->depth - 1]) { put(out, ","); }
        out->first[out->depth - 1] = false;
    }
    if (key != NULL) { quoted(out, key, true); put(out, ":"); }
}

static void begin(writer *out, const char *key, char delimiter)
{
    if (!out->json) { return; }
    if (out->depth == 8) { out->failed = true; return; }
    prefix(out, key);
    put(out, "%c", delimiter);
    out->first[out->depth++] = true;
}

static void end(writer *out, char delimiter)
{
    if (!out->json) { return; }
    if (out->depth == 0) { out->failed = true; return; }
    --out->depth;
    put(out, "%c", delimiter);
}

static void context(writer *out, const char *type, const char *profile, uint32_t repetition,
                      const char *workload, size_t item)
{
    out->type = type;
    out->profile = profile;
    out->repetition = repetition;
    out->workload = workload;
    out->item = item;
}

static void value(writer *out, const char *key, const char *text, bool string)
{
    if (out->json) {
        prefix(out, key);
        if (text == NULL) { put(out, "null"); }
        else if (string) { quoted(out, text, true); }
        else { put(out, "%s", text); }
    } else {
        quoted(out, out->type, true); put(out, ",");
        quoted(out, out->profile, true); put(out, ",%u,", out->repetition);
        quoted(out, out->workload, true); put(out, ",%zu,", out->item);
        quoted(out, key, true); put(out, ",");
        quoted(out, text != NULL ? text : "", string); put(out, "\r\n");
    }
}

static void number(writer *out, const char *key, uint64_t number_value)
{
    char text[32];
    (void)snprintf(text, sizeof(text), "%" PRIu64, number_value);
    value(out, key, text, false);
}

static void real(writer *out, const char *key, double number_value, bool available)
{
    char text[64];
    if (!available || !(number_value <= DBL_MAX && number_value >= -DBL_MAX)) { value(out, key, NULL, false); return; }
    (void)snprintf(text, sizeof(text), "%.17g", number_value);
    value(out, key, text, false);
}

static void flag(writer *out, const char *key, bool enabled)
{
    value(out, key, enabled ? "true" : "false", false);
}

static void wide(writer *out, const char *key, const wchar_t *text)
{
    char encoded[512];
    if (text[0] == L'\0' || WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1,
                                               encoded, sizeof(encoded), NULL, NULL) == 0) {
        value(out, key, NULL, true);
    } else { value(out, key, encoded, true); }
}

static void metrics(writer *out, const char *name, const dp_metrics *data, bool available, bool percentiles)
{
    char key[80];
#define KEY(field) (void)snprintf(key, sizeof(key), "%s%s", name, field)
#define REAL(field, member) do { KEY(field); real(out, key, data->member, available); } while (0)
    KEY("bytes"); if (available) { number(out, key, data->total_bytes); } else { value(out, key, NULL, false); }
    KEY("samples"); if (available) { number(out, key, data->completed_operations); } else { value(out, key, NULL, false); }
    REAL("elapsed_seconds", elapsed_seconds); REAL("mb_per_second", megabytes_per_second);
    REAL("mib_per_second", mebibytes_per_second); REAL("iops", iops);
    REAL("mean_latency_us", mean_latency_us); REAL("min_latency_us", min_latency_us); REAL("max_latency_us", max_latency_us);
    available = available && percentiles;
    REAL("p50_latency_us", p50_latency_us); REAL("p95_latency_us", p95_latency_us);
    REAL("p99_latency_us", p99_latency_us); REAL("p999_latency_us", p999_latency_us);
#undef REAL
#undef KEY
}

static void phase_fields(writer *out, const char *name, const dp_phase_result *phase, bool attempted, bool asynchronous)
{
    char key[80];
#define KEY(field) (void)snprintf(key, sizeof(key), "%s%s", name, field)
#define COUNT(field) do { KEY(#field); if (attempted && asynchronous) { number(out, key, phase->field); } \
    else { value(out, key, NULL, false); } } while (0)
    KEY("attempted"); flag(out, key, attempted);
    KEY("stop_reason"); value(out, key, attempted ? dp_stop_name(phase->stop) : NULL, true);
    KEY("has_metrics"); flag(out, key, attempted && phase->has_metrics);
    metrics(out, name, &phase->metrics, attempted && phase->has_metrics, true);
    COUNT(submitted); COUNT(completion_packets); COUNT(immediate_successes); COUNT(pending_returns);
    COUNT(cancelled_operations); COUNT(peak_outstanding); COUNT(rejected_submissions);
    COUNT(failed_completions); COUNT(partial_completions); COUNT(late_completions);
    COUNT(fallback_completions);
    KEY("drained"); if (attempted && asynchronous) { flag(out, key, phase->drained); } else { value(out, key, NULL, false); }
#undef COUNT
#undef KEY
}

bool dp_report_serialize(const dp_suite_report *report, dp_output_format format,
                         char *buffer, size_t capacity, size_t *length)
{
    writer out = {0};
    const dp_config *config;
    if (report == NULL || buffer == NULL || capacity == 0 || length == NULL ||
        (format != DP_OUTPUT_CSV && format != DP_OUTPUT_JSON) || report->result_count > DP_MAX_RESULTS ||
        report->aggregate_count > DP_MAX_AGGREGATES || report->device.disk_count > DP_MAX_DISKS ||
        report->config.profile_index >= 4 || report->writes.reserved > report->writes.limit) { return false; }
    for (size_t index = 0; index < report->result_count; ++index) {
        if (report->results[index].profile_index >= 4) { return false; }
    }
    for (size_t index = 0; index < report->aggregate_count; ++index) {
        if (report->aggregates[index].profile_index >= 4 ||
            report->aggregates[index].included > report->aggregates[index].planned) { return false; }
    }
    *length = 0;
    buffer[0] = '\0';
    out.buffer = buffer; out.capacity = capacity; out.json = format == DP_OUTPUT_JSON;
    config = &report->config;
    if (!out.json) { put(&out, "record_type,profile,repetition,workload,item,field,value\r\n"); }
    context(&out, "run", "", 0, "", 0);
    begin(&out, NULL, '{');
    value(&out, "version", DP_VERSION, true); number(&out, "schema_version", 1);
    number(&out, "qpc_frequency_hz", report->qpc_frequency);
    number(&out, "exit_code", (uint64_t)report->exit_code); flag(&out, "complete", report->complete);
    value(&out, "outcome", dp_suite_outcome(report), true);
    value(&out, "limitations", limitations, true);
    value(&out, "aggregate_convention", "duration-complete repetitions only; total bytes/total time; total operations/total time; operation-weighted mean latency; min/max extrema; percentiles unavailable (not pooled)", true);
    context(&out, "parameters", "", 0, "", 0);
    begin(&out, "parameters", '{');
    { wchar_t drive[] = {config->drive, L'\0'}; wide(&out, "drive", drive); }
    wide(&out, "profile", config->all_profiles ? L"all" : dp_profiles(NULL)[config->profile_index].id);
    value(&out, "engine", config->synchronous ? "synchronous" : "iocp", true);
    number(&out, "file_size_bytes", config->file_size); number(&out, "duration_seconds", config->duration_seconds);
    number(&out, "warmup_seconds", config->warmup_seconds); number(&out, "repetitions", config->repetitions);
    number(&out, "threads", config->threads); flag(&out, "read", config->run_read); flag(&out, "write", config->run_write);
    flag(&out, "write_through", config->write_through); flag(&out, "writes_confirmed", config->confirm_writes);
    flag(&out, "require_complete", config->require_complete);
    flag(&out, "block_override_explicit", config->block_override); flag(&out, "queue_override_explicit", config->queue_override);
    number(&out, "write_budget_bytes", config->write_budget);
    if (config->all_profiles && !config->block_override) { value(&out, "block_size_override", NULL, false); }
    else { number(&out, "block_size_override", config->block_size); }
    if (config->all_profiles && !config->queue_override) { value(&out, "queue_depth_override", NULL, false); }
    else { number(&out, "queue_depth_override", config->queue_depth); }
    end(&out, '}');
    context(&out, "volume", "", 0, "", 0);
    begin(&out, "volume", '{');
    wide(&out, "identifier", report->device.volume_id); flag(&out, "target_verified", report->target_verified);
    flag(&out, "capacity_available", report->device.capacity_available);
    if (report->device.capacity_available) {
        number(&out, "total_capacity_bytes", report->device.total_capacity);
        number(&out, "available_capacity_bytes", report->device.available_capacity);
    } else { value(&out, "total_capacity_bytes", NULL, false); value(&out, "available_capacity_bytes", NULL, false); }
    if (report->device.alignment_available) {
        number(&out, "logical_sector_bytes", report->device.logical_sector_size);
        number(&out, "physical_sector_bytes", report->device.physical_sector_size);
    } else { value(&out, "logical_sector_bytes", NULL, false); value(&out, "physical_sector_bytes", NULL, false); }
    flag(&out, "topology_available", report->device.topology_available);
    flag(&out, "topology_truncated", report->device.topology_truncated); number(&out, "topology_error", report->device.topology_error);
    begin(&out, "physical_disks", '[');
    for (size_t index = 0; index < report->device.disk_count; ++index) {
        const dp_physical_disk *disk = &report->device.disks[index];
        context(&out, "physical_disk", "", 0, "", index);
        begin(&out, NULL, '{');
        number(&out, "number", disk->number); flag(&out, "metadata_available", disk->metadata_available);
        value(&out, "model", disk->model[0] != '\0' ? disk->model : NULL, true);
        value(&out, "bus", disk->bus[0] != '\0' ? disk->bus : NULL, true);
        value(&out, "firmware", disk->firmware[0] != '\0' ? disk->firmware : NULL, true);
        number(&out, "query_error", disk->query_error); end(&out, '}');
    }
    end(&out, ']'); end(&out, '}');
    begin(&out, "results", '[');
    for (size_t index = 0; index < report->result_count; ++index) {
        const dp_run_result *row = &report->results[index];
        char profile[64];
        (void)snprintf(profile, sizeof(profile), "%ls", dp_profiles(NULL)[row->profile_index].id);
        context(&out, "result", profile, row->repetition, row->write ? "write" : "read", index);
        begin(&out, NULL, '{');
        value(&out, "profile", profile, true); number(&out, "repetition", row->repetition);
        value(&out, "workload", row->write ? "write" : "read", true); value(&out, "status", dp_run_status_name(row->status), true);
        number(&out, "block_size_bytes", row->block_size); number(&out, "queue_depth", row->queue_depth);
        number(&out, "actual_written_bytes", row->written_bytes); number(&out, "reserved_write_bytes", row->reserved_bytes);
        phase_fields(&out, "warmup_", &row->warmup, row->warmup_attempted, !config->synchronous);
        phase_fields(&out, "measurement_", &row->measurement, row->measurement_attempted, !config->synchronous);
        end(&out, '}');
    }
    end(&out, ']'); begin(&out, "aggregates", '[');
    for (size_t index = 0; index < report->aggregate_count; ++index) {
        const dp_aggregate *aggregate = &report->aggregates[index];
        char profile[64];
        (void)snprintf(profile, sizeof(profile), "%ls", dp_profiles(NULL)[aggregate->profile_index].id);
        context(&out, "aggregate", profile, 0, aggregate->write ? "write" : "read", index);
        begin(&out, NULL, '{');
        value(&out, "profile", profile, true); value(&out, "workload", aggregate->write ? "write" : "read", true);
        number(&out, "planned_repetitions", aggregate->planned); number(&out, "included_repetitions", aggregate->included);
        number(&out, "excluded_repetitions", aggregate->planned - aggregate->included);
        metrics(&out, "", &aggregate->metrics, aggregate->included != 0, false);
        end(&out, '}');
    }
    end(&out, ']'); context(&out, "writes", "", 0, "", 0); begin(&out, "writes", '{');
    number(&out, "budget_bytes", report->writes.limit); number(&out, "reserved_bytes", report->writes.reserved);
    number(&out, "completed_bytes", report->writes.completed); number(&out, "preparation_bytes", report->writes.preparation);
    number(&out, "warmup_bytes", report->writes.warmup); number(&out, "measurement_bytes", report->writes.measurement);
    number(&out, "remaining_budget_bytes", report->writes.limit - report->writes.reserved);
    end(&out, '}'); context(&out, "cleanup", "", 0, "", 0); begin(&out, "cleanup", '{');
    flag(&out, "file_created", report->file_created); value(&out, "creation_mode", "CREATE_NEW", true);
    flag(&out, "delete_on_close", true); flag(&out, "verified", report->cleanup_verified);
    end(&out, '}'); end(&out, '}');
    if (out.json) { put(&out, "\n"); }
    if (out.failed) { buffer[0] = '\0'; return false; }
    *length = out.used;
    return true;
}

bool dp_report_print(const dp_suite_report *report, FILE *output)
{
    const dp_profile *profiles = dp_profiles(NULL);
    (void)fprintf(output, "\nDiskPulse %s | drive %lc | %s | T1 | repetitions %u\n", DP_VERSION,
        report->config.drive, report->config.synchronous ? "synchronous" : "IOCP", report->config.repetitions);
    (void)fprintf(output, "Volume: %ls | logical/physical sectors: %u/%u bytes\n", report->device.volume_id,
        report->device.logical_sector_size, report->device.physical_sector_size);
    if (report->device.capacity_available) {
        (void)fprintf(output, "Capacity: %" PRIu64 " bytes; available at setup: %" PRIu64 " bytes\n",
            report->device.total_capacity, report->device.available_capacity);
    }
    if (!report->device.topology_available) { (void)fprintf(output, "Physical device metadata unavailable (error %u).\n", report->device.topology_error); }
    for (size_t index = 0; index < report->device.disk_count; ++index) {
        const dp_physical_disk *disk = &report->device.disks[index];
        (void)fprintf(output, "Disk %u | model: %s | bus: %s | firmware: %s | query error: %u\n",
            disk->number, disk->model[0] ? disk->model : "unavailable", disk->bus[0] ? disk->bus : "unavailable",
            disk->firmware[0] ? disk->firmware : "unavailable", disk->query_error);
    }
    (void)fprintf(output, "\nProfile        Rep Mode   Block QD       MB/s      MiB/s       IOPS   Samples    Seconds Status / stop\n");
    for (size_t index = 0; index < report->result_count; ++index) {
        const dp_run_result *row = &report->results[index];
        const dp_metrics *m = &row->measurement.metrics;
        (void)fprintf(output, "%-14ls %2u %-5s %7" PRIu64 " %3u ", profiles[row->profile_index].label,
            row->repetition, row->write ? "Write" : "Read", row->block_size, row->queue_depth);
        if (row->measurement.has_metrics) {
            (void)fprintf(output, "%10.3f %10.3f %10.3f %9" PRIu64 " %10.6f ", m->megabytes_per_second,
                m->mebibytes_per_second, m->iops, m->completed_operations, m->elapsed_seconds);
        } else { (void)fprintf(output, "         -          -          -         -          - "); }
        (void)fprintf(output, "%s / %s\n", dp_run_status_name(row->status),
            row->measurement_attempted ? dp_stop_name(row->measurement.stop) : "not measured");
    }
    (void)fprintf(output, "\nLatency in microseconds (individual repetitions):\nProfile        Rep Mode        Mean        Min        P50        P95        P99      P99.9        Max\n");
    for (size_t index = 0; index < report->result_count; ++index) {
        const dp_run_result *row = &report->results[index];
        const dp_metrics *m = &row->measurement.metrics;
        if (!row->measurement.has_metrics) { continue; }
        (void)fprintf(output, "%-14ls %2u %-5s %10.3f %10.3f %10.3f %10.3f %10.3f %10.3f %10.3f\n",
            profiles[row->profile_index].label, row->repetition, row->write ? "Write" : "Read", m->mean_latency_us,
            m->min_latency_us, m->p50_latency_us, m->p95_latency_us, m->p99_latency_us, m->p999_latency_us, m->max_latency_us);
    }
    (void)fprintf(output, "\nAggregates: duration-complete repetitions only; total bytes/time, operations/time, operation-weighted mean latency.\nNo aggregate/pooled percentiles are computed.\n");
    for (size_t index = 0; index < report->aggregate_count; ++index) {
        const dp_aggregate *a = &report->aggregates[index];
        (void)fprintf(output, "%-14ls %-5s included %u/%u", profiles[a->profile_index].label,
            a->write ? "Write" : "Read", a->included, a->planned);
        if (a->included != 0) {
            (void)fprintf(output, ": %.3f MB/s, %.3f IOPS, mean/min/max %.3f/%.3f/%.3f us",
                a->metrics.megabytes_per_second, a->metrics.iops, a->metrics.mean_latency_us,
                a->metrics.min_latency_us, a->metrics.max_latency_us);
        }
        (void)fputc('\n', output);
    }
    (void)fprintf(output, "Suite complete: %s; actual writes: %" PRIu64 "; cleanup verified: %s\nLimitations: %s\n",
        report->complete ? "yes" : "no", report->writes.completed, report->cleanup_verified ? "yes" : "no", limitations);
    return fflush(output) == 0 && ferror(output) == 0;
}
