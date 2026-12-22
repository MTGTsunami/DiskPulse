#include "scan.h"
#include <float.h>
#include <inttypes.h>
#include <stdarg.h>
#include <string.h>

static const char *limitations = "Read-only logical readability, not physical NAND integrity. Live volumes are not locked or snapshotted. "
    "TRIM/FTL/caches may satisfy reads without testing every physical cell. Latency includes positioning and synchronous read; elapsed includes throttling, monitoring, scrubbing and progress. "
    "Percentiles are log2 histogram upper estimates (64 subdivisions/octave, <=1.5625% bin width, plus QPC quantization). "
    "All attempts, including failures/retries, enter latency statistics. Only complete reads verify unique bytes; partial requests remain unverified unless a retry/subdivision succeeds. "
    "Error/slow/final-range lists cap at 256 each; map caps at 256 logical regions. Slow observations are not proof of damage. "
    "SMART changes can result from other activity or diagnostic queries; no causation is asserted. Native NVMe scans only. "
    "Rate limiting prepays every request including first/last and retries; admission credit is bounded to one request. "
    "Temperature monitoring is opt-in and stops on unavailable data; blocked driver calls can delay polls. "
    "Consecutive-error counts concern initial block requests only; recovery does not reset them. No volume boundary bypass, repair, remap, self-test or writes are issued.";

typedef struct scan_writer {
    char *data; size_t capacity, used, depth; bool failed, json, first[8]; const char *section; size_t index;
} scan_writer;
const char *dp_scan_identity_name(dp_scan_identity_state state)
{
    switch (state) {
    case DP_SCAN_ID_RESOLVED: return "resolved_not_verified";
    case DP_SCAN_ID_VERIFIED: return "verified";
    case DP_SCAN_ID_QUERY_FAILED: return "verification_query_failed";
    case DP_SCAN_ID_MISMATCH: return "mismatch";
    default: return "unresolved";
    }
}
const char *dp_scan_cleanup_name(dp_scan_cleanup_state state)
{
    switch (state) {
    case DP_SCAN_CLEANUP_NONE_OPENED: return "no_handle_opened";
    case DP_SCAN_CLEANUP_CLOSED: return "all_opened_handles_closed";
    case DP_SCAN_CLEANUP_FAILED: return "cleanup_failed";
    default: return "unknown";
    }
}
static void put(scan_writer *out, const char *format, ...)
{
    va_list args; int length;
    if (out->failed) { return; }
    va_start(args, format); length = vsnprintf(out->data + out->used, out->capacity - out->used, format, args); va_end(args);
    if (length < 0 || (size_t)length >= out->capacity - out->used) { out->failed = true; return; }
    out->used += (size_t)length;
}
static void quote(scan_writer *out, const char *text, bool numeric)
{
    if (text == NULL) { put(out, out->json ? "null" : "\"\""); return; }
    put(out, "\"");
    if (!out->json && !numeric) {
        const char *first = text; while (*first == ' ') { ++first; }
        const char *decimal = text;
        if (*decimal == '-') { ++decimal; }
        bool decimal_valid = *decimal >= '0' && *decimal <= '9';
        while (*decimal >= '0' && *decimal <= '9') { ++decimal; }
        if (*decimal == '.') {
            ++decimal; decimal_valid = decimal_valid && *decimal >= '0' && *decimal <= '9';
            while (*decimal >= '0' && *decimal <= '9') { ++decimal; }
        }
        decimal_valid = decimal_valid && *decimal == '\0';
        if (*first && strchr("=+-@\r\n\t", *first) && !decimal_valid) { put(out, "'"); }
    }
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (out->json) {
            if (*p == '"' || *p == '\\') { put(out, "\\%c", (int)*p); }
            else if (*p < 32) { put(out, "\\u%04x", (unsigned int)*p); }
            else { put(out, "%c", (int)*p); }
        } else { if (*p == '"') { put(out, "\""); } put(out, "%c", (int)*p); }
    }
    put(out, "\"");
}
static void prefix(scan_writer *out, const char *key)
{
    if (out->depth != 0) { if (!out->first[out->depth - 1]) { put(out, ","); } out->first[out->depth - 1] = false; }
    if (key != NULL) { quote(out, key, false); put(out, ":"); }
}
static void begin(scan_writer *out, const char *key, char delimiter)
{
    if (!out->json) { return; }
    if (out->depth == 8) { out->failed = true; return; }
    prefix(out, key); put(out, "%c", delimiter); out->first[out->depth++] = true;
}
static void end(scan_writer *out, char delimiter) { if (out->json && out->depth != 0) { --out->depth; put(out, "%c", delimiter); } }
static void field(scan_writer *out, const char *key, const char *text, const char *unit, bool number)
{
    if (out->json) { prefix(out, key); if (number && text != NULL) { put(out, "%s", text); } else { quote(out, text, false); } }
    else {
        quote(out, out->section, false); put(out, ",%zu,", out->index); quote(out, key, false); put(out, ",");
        quote(out, text, number); put(out, ","); quote(out, unit, false); put(out, "\r\n");
    }
}
static void integer(scan_writer *out, const char *key, uint64_t value, const char *unit)
{
    char text[32]; (void)snprintf(text, sizeof(text), "%" PRIu64, value);
    field(out, key, text, unit, false); /* Decimal strings keep all 64-bit offsets exact in JSON. */
}
static void optional_integer(scan_writer *out, const char *key, uint64_t value, const char *unit, bool known)
{
    if (known) { integer(out, key, value, unit); } else { field(out, key, NULL, unit, false); }
}
static void real(scan_writer *out, const char *key, double value, const char *unit, bool valid)
{
    char text[64];
    if (!valid || !(value >= -DBL_MAX && value <= DBL_MAX)) { field(out, key, NULL, unit, true); return; }
    (void)snprintf(text, sizeof(text), "%.17g", value); field(out, key, text, unit, true);
}
static void boolean(scan_writer *out, const char *key, bool value) { field(out, key, value ? "true" : "false", "boolean", true); }
static void wide(scan_writer *out, const char *key, const wchar_t *text)
{
    char utf8[512];
    if (text[0] != 0 && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, utf8, sizeof(utf8), NULL, NULL)) { field(out, key, utf8, "", false); }
    else { field(out, key, NULL, "", false); }
}
static const char *region_name(dp_scan_region_state state)
{
    switch (state) {
    case DP_SCAN_GOOD: return "successfully_read";
    case DP_SCAN_SLOW: return "slow";
    case DP_SCAN_UNREADABLE: return "unreadable";
    case DP_SCAN_UNVERIFIED: return "unverified";
    default: return "unscanned";
    }
}
static const char *map_state(const dp_scan_region *region)
{
    if (region->unreadable != 0) { return "unreadable"; }
    if (region->unverified != 0) { return "unverified"; }
    if (region->good == 0) { return "unscanned"; }
    if (region->good != region->length) { return "mixed_read_and_unscanned"; }
    return region->slow_observations != 0 ? "slow" : "successfully_read";
}
static void events(scan_writer *out, const char *name, const dp_scan_event *array, size_t count, uint64_t frequency, bool terminal)
{
    begin(out, name, '['); out->section = name;
    for (size_t index = 0; index < count; ++index) {
        const dp_scan_event *event = &array[index]; out->index = index; begin(out, NULL, '{');
        integer(out, "offset", event->offset, "bytes in selected scope"); integer(out, "length", event->length, "bytes");
        integer(out, "transferred", event->transferred, "bytes in this attempt"); integer(out, "windows_error", event->error, "code");
        field(out, "classification", terminal ? region_name(event->region_state) :
            (event->error == 0 && event->transferred == event->length ? "slow_successful_read" : dp_scan_error_name(event->kind)), "", false);
        real(out, "elapsed_timestamp_seconds", event->elapsed_seconds, "seconds since started_utc", true);
        real(out, "latency_ms", frequency != 0 ? (double)event->latency_ticks * 1000.0 / (double)frequency : 0, "milliseconds", !terminal && frequency != 0);
        end(out, '}');
    }
    end(out, ']');
}
static bool counter_text_valid(const char *text)
{
    const char *maximum="340282366920938463463374607431768211455";
    size_t length=strlen(text);
    if (length==0 || length>39 || (length>1 && text[0]=='0')) { return false; }
    for (size_t index=0; index<length; ++index) { if (text[index]<'0' || text[index]>'9') { return false; } }
    return length<39 || strcmp(text,maximum)<=0;
}
const char *dp_snapshot_comparison(const dp_scan_health_sample *old, const dp_scan_health_sample *newer, bool identity_verified, size_t index)
{
    if (old==NULL || newer==NULL || index>=DP_SCAN_HEALTH_FIELDS) { return "unavailable"; }
    const dp_health_field *before = &old->fields[index], *after = &newer->fields[index];
    if (!old->valid || !newer->valid || before->state != DP_HEALTH_AVAILABLE || after->state != DP_HEALTH_AVAILABLE) { return "unavailable"; }
    if (old->property != newer->property || strcmp(old->model, newer->model) != 0 ||
        strcmp(old->firmware, newer->firmware) != 0 || !identity_verified) { return "identity_or_scope_changed"; }
    if (!counter_text_valid(before->raw) || !counter_text_valid(after->raw)) { return "invalid_counter_or_raw_value"; }
    if (strcmp(before->raw, after->raw) == 0) {
        return strlen(before->raw)==39 && strcmp(before->raw,"340282366920938463463374607431768211455")==0 ? "maximum_counter_unchanged_saturation_possible" : "unchanged";
    }
    if (index == 0) { return "warning_bitmask_changed"; }
    size_t old_length = strlen(before->raw), new_length = strlen(after->raw);
    return new_length > old_length || (new_length == old_length && strcmp(after->raw, before->raw) > 0) ? "increased" : "decreased_reset_possible";
}
static const char *health_trend(const dp_scan_report *report, size_t index)
{ return dp_snapshot_comparison(&report->before,&report->after,report->end_identity_verified,index); }

static const char *health_name(size_t index)
{
    static const char *names[] = {"critical_warning", "composite_temperature", "media_integrity_errors", "error_log_entries", "available_spare", "percentage_used", "data_units_read", "data_units_written"};
    return names[index];
}
const char *dp_snapshot_field_name(size_t index) { return index<DP_SCAN_HEALTH_FIELDS ? health_name(index) : ""; }

bool dp_scan_serialize(const dp_scan_report *report, dp_output_format format, char *buffer, size_t capacity, size_t *length)
{
    scan_writer out = {0};
    uint64_t processed;
    if (report == NULL || buffer == NULL || capacity == 0 || length == NULL ||
        (format != DP_OUTPUT_JSON && format != DP_OUTPUT_CSV) || report->map_count > DP_SCAN_MAP_REGIONS ||
        report->error_count > DP_SCAN_MAX_EVENTS || report->slow_count > DP_SCAN_MAX_EVENTS || report->failed_range_count > DP_SCAN_MAX_EVENTS ||
        report->options.threshold_count > DP_SCAN_MAX_THRESHOLDS || report->good_bytes > report->options.length ||
        report->unreadable_bytes > report->options.length - report->good_bytes ||
        report->unverified_bytes > report->options.length - report->good_bytes - report->unreadable_bytes) { return false; }
    processed = report->good_bytes + report->unreadable_bytes + report->unverified_bytes;
    uint64_t map_end = report->options.offset;
    for (size_t index = 0; index < report->map_count; ++index) {
        const dp_scan_region *region = &report->map[index];
        if (region->offset != map_end || region->length == 0 || region->offset < report->options.offset ||
            region->offset - report->options.offset > report->options.length ||
            region->length > report->options.length - (region->offset - report->options.offset) ||
            region->good > region->length || region->slow > region->good ||
            region->unreadable > region->length - region->good ||
            region->unverified > region->length - region->good - region->unreadable || region->length > UINT64_MAX - map_end) { return false; }
        map_end += region->length;
    }
    if (report->map_count != 0 && map_end - report->options.offset != report->options.length) { return false; }
    out.data = buffer; out.capacity = capacity; out.json = format == DP_OUTPUT_JSON; out.section = "scan";
    buffer[0] = '\0'; *length = 0;
    if (!out.json) { put(&out, "section,index,field,value,unit\r\n"); }
    begin(&out, NULL, '{'); field(&out, "version", DP_VERSION, "", false); field(&out, "mode", "scan", "", false);
    field(&out, "status", dp_scan_status_name(report->status), "", false); integer(&out, "exit_code", (uint64_t)report->exit_code, "code");
    integer(&out, "windows_error", report->error, "code"); field(&out, "message", report->message, "", false);
    field(&out, "limitations", limitations, "", false); integer(&out, "scan_write_bytes", 0, "bytes"); boolean(&out, "benchmark_file_created", false);
    out.section = "target"; begin(&out, "target", '{'); wide(&out, "path", report->target.path);
    field(&out, "requested_target_kind", report->options.by_drive ? "drive" : "disk", "", false);
    optional_integer(&out, "requested_disk_number", report->options.disk, "requested, not verified", !report->options.by_drive);
    wchar_t requested_drive[2] = {report->options.by_drive ? report->options.drive : 0, 0};
    wide(&out, "requested_drive", requested_drive);
    if (report->target.open_attempted) { wide(&out, "attempted_device_path", report->target.path); }
    else { field(&out, "attempted_device_path", NULL, "no open attempted", false); }
    boolean(&out, "open_attempted", report->target.open_attempted);
    field(&out, "scope", report->options.by_drive ? "volume_relative" : "physical_device_relative", "", false);
    optional_integer(&out, "resolved_disk_number", report->target.disk, "observed, may mismatch request", report->target.disk_resolved);
    optional_integer(&out, "verified_disk_number", report->target.disk, "verified number", report->target.number_verified);
    optional_integer(&out, "disk_number", report->target.disk, "compatibility alias of verified_disk_number", report->target.number_verified);
    optional_integer(&out, "partition_number", report->target.partition, "observed", report->target.disk_resolved);
    field(&out, "identity_verification_state", dp_scan_identity_name(report->target.identity_state), "", false);
    field(&out, "model", report->target.metadata.model[0] ? report->target.metadata.model : NULL, "", false);
    field(&out, "firmware", report->target.metadata.firmware[0] ? report->target.metadata.firmware : NULL, "", false);
    field(&out, "bus", report->target.metadata.bus[0] ? report->target.metadata.bus : NULL, "", false);
    integer(&out, "capacity", report->target.capacity, "bytes in selected scope"); integer(&out, "physical_start", report->target.physical_start, "volume extent start on disk");
    integer(&out, "logical_sector", report->target.logical_sector, "bytes"); integer(&out, "physical_sector", report->target.physical_sector, "bytes");
    boolean(&out, "read_gates_passed_before", report->target.verified); boolean(&out, "verified_before", report->target.verified); boolean(&out, "verified_after", report->end_identity_verified);
    field(&out, "handle_cleanup_state", dp_scan_cleanup_name(report->cleanup.state), "raw scan handle only", false);
    integer(&out, "handles_opened", report->cleanup.opened, "raw scan handles");
    integer(&out, "handle_close_successes", report->cleanup.closed, "raw scan handles");
    integer(&out, "cleanup_windows_error", report->cleanup.windows_error, "code");
    if (report->cleanup.state == DP_SCAN_CLEANUP_CLOSED || report->cleanup.state == DP_SCAN_CLEANUP_FAILED) {
        boolean(&out, "handles_closed", report->cleanup.state == DP_SCAN_CLEANUP_CLOSED);
    } else { field(&out, "handles_closed", NULL, "not applicable or unknown; inspect handle_cleanup_state", false); }
    end(&out, '}');
    out.section = "parameters"; begin(&out, "parameters", '{');
    integer(&out, "offset", report->options.offset, "bytes in selected scope"); integer(&out, "length", report->options.length, "bytes");
    boolean(&out, "full_requested", report->options.full); boolean(&out, "confirmed", report->options.confirmed);
    integer(&out, "block_size", report->options.block_size, "bytes"); integer(&out, "rate_limit", report->options.rate_limit, "bytes/s; zero=unlimited");
    integer(&out, "retries_per_region", report->options.retries, "count"); integer(&out, "max_extra_requests", report->options.max_extra_requests, "count");
    integer(&out,"max_consecutive_errors",report->options.max_consecutive_errors,"initial read requests");
    boolean(&out,"temperature_monitor_enabled",report->options.temperature_limit!=0);
    optional_integer(&out,"temperature_limit_celsius",report->options.temperature_limit,"Celsius",report->options.temperature_limit!=0);
    optional_integer(&out,"temperature_interval_seconds",report->options.temperature_interval,"seconds after previous poll completed",report->options.temperature_limit!=0);
    field(&out,"rate_limit_policy","prepaid_requests_one_block_burst_no_saved_credit","",false);
    integer(&out, "slow_threshold_ms", report->options.slow_ms, "milliseconds"); boolean(&out, "subdivide", report->options.subdivide);
    boolean(&out, "health_enabled", !report->options.no_health); end(&out, '}');
    out.section = "totals"; begin(&out, "totals", '{');
    field(&out, "started_utc", report->started_utc[0] ? report->started_utc : NULL, "UTC anchor for elapsed timestamps", false);
    integer(&out, "qpc_frequency", report->frequency, "ticks/second");
    integer(&out, "bytes_attempted", report->attempted_bytes, "logical requested bytes, includes repeats");
    integer(&out, "bytes_transferred", report->transferred_bytes, "reported bytes, includes repeats/partials");
    integer(&out, "bytes_successfully_read", report->good_bytes, "unique bytes");
    integer(&out, "unreadable_bytes", report->unreadable_bytes, "unique bytes"); integer(&out, "unverified_bytes", report->unverified_bytes, "unique bytes");
    integer(&out, "failed_or_unverified_bytes", report->unreadable_bytes + report->unverified_bytes, "unique bytes");
    integer(&out, "unscanned_bytes", report->options.length - processed, "unique bytes");
    real(&out, "coverage_percent", report->options.length ? 100.0 * (double)report->good_bytes / (double)report->options.length : 0,
        "successfully read / requested range", report->map_count != 0);
    real(&out, "processed_percent", report->options.length ? 100.0 * (double)processed / (double)report->options.length : 0,
        "final classified / requested range", report->map_count != 0);
    real(&out, "target_read_percent", report->target.capacity ? 100.0 * (double)report->good_bytes / (double)report->target.capacity : 0,
        "successfully read / capacity in selected scope", report->target.verified);
    real(&out, "elapsed_seconds", report->elapsed_seconds, "seconds; includes monitor polls; excludes setup and before/after health snapshots", report->frequency != 0);
    real(&out, "mb_per_second", report->elapsed_seconds > 0 ? (double)report->good_bytes / report->elapsed_seconds / 1000000.0 : 0, "decimal MB/s", report->elapsed_seconds > 0);
    real(&out, "mib_per_second", report->elapsed_seconds > 0 ? (double)report->good_bytes / report->elapsed_seconds / 1048576.0 : 0, "binary MiB/s", report->elapsed_seconds > 0);
    integer(&out, "requests", report->requests, "count"); integer(&out, "read_errors", report->read_errors, "attempt count");
    integer(&out,"initial_read_errors",report->initial_read_errors,"count");
    integer(&out,"consecutive_initial_errors",report->consecutive_initial_errors,"count");
    integer(&out,"peak_consecutive_initial_errors",report->peak_consecutive_initial_errors,"count");
    integer(&out, "slow_requests", report->slow_requests, "attempt count"); integer(&out, "retry_count", report->retries, "count");
    integer(&out, "subdivision_count", report->subdivisions, "split nodes"); integer(&out, "subdivision_requests", report->subdivision_requests, "count");
    integer(&out, "extra_requests", report->extra_requests, "retry + subdivision requests");
    integer(&out, "dropped_error_records", report->dropped_errors, "count"); integer(&out, "dropped_slow_records", report->dropped_slow, "count");
    integer(&out, "dropped_final_ranges", report->dropped_ranges, "count"); end(&out, '}');
    out.section = "latency"; begin(&out, "latency", '{');
    bool samples = report->latency.count != 0 && report->frequency != 0;
    integer(&out, "sample_count", report->latency.count, "all attempts");
    double scale = report->frequency != 0 ? 1000.0 / (double)report->frequency : 0;
    real(&out, "mean_ms", samples ? report->latency.sum_ticks / (double)report->latency.count * scale : 0, "milliseconds", samples);
    real(&out, "min_ms", (double)report->latency.minimum * scale, "milliseconds", samples);
    real(&out, "max_ms", (double)report->latency.maximum * scale, "milliseconds", samples);
    { const unsigned int ranks[] = {500,950,990,999}; const char *names[] = {"p50_upper_ms","p95_upper_ms","p99_upper_ms","p999_upper_ms"};
      for (size_t index = 0; index < 4; ++index) { uint64_t ticks = 0; bool valid = dp_scan_percentile(&report->latency, ranks[index], &ticks);
          real(&out, names[index], (double)ticks * scale, "histogram upper estimate, milliseconds", valid && samples); } }
    { const char *names[] = {"over_1_ms","over_10_ms","over_100_ms","over_1000_ms"};
      for (size_t index = 0; index < 4; ++index) { integer(&out, names[index], report->latency.over_ms[index], "strictly exceeding threshold"); } }
    begin(&out, "histogram", '['); out.section = "histogram";
    for (size_t index = 0; index <= report->options.threshold_count; ++index) {
        out.index = index; begin(&out, NULL, '{');
        if (index < report->options.threshold_count) { integer(&out, "upper_inclusive_ms", report->options.thresholds[index], "milliseconds"); }
        else { field(&out, "upper_inclusive_ms", NULL, "overflow bucket", true); }
        integer(&out, "count", report->latency.display[index], "requests"); end(&out, '}');
    }
    end(&out, ']'); end(&out, '}');
    out.section="temperature_monitor"; out.index=0; begin(&out,"temperature_monitor",'{');
    integer(&out,"poll_count",report->temperature_polls,"count"); integer(&out,"valid_samples",report->temperature_valid_samples,"count");
    field(&out,"last_state",report->temperature_polls ? dp_health_state_name(report->temperature.state) : "not_attempted","",false);
    optional_integer(&out,"last_kelvin_raw",report->temperature.kelvin,"Kelvin",report->temperature.value_reported);
    bool valid_temperature=report->temperature_polls!=0 && dp_health_temperature_valid(&report->temperature);
    real(&out,"last_celsius",(double)report->temperature.kelvin-273.15,"Celsius",valid_temperature);
    real(&out,"maximum_celsius",(double)report->maximum_temperature_kelvin-273.15,"Celsius",report->temperature_valid_samples!=0);
    real(&out,"last_poll_elapsed_seconds",report->temperature_last_elapsed,"seconds since scan start",report->temperature_polls!=0);
    boolean(&out,"identity_verified",report->temperature.identity_verified);
    integer(&out,"windows_error",report->temperature.windows_error,"code"); integer(&out,"cleanup_error",report->temperature.cleanup_error,"code");
    integer(&out,"property_id",report->temperature.property,"Windows protocol property");
    field(&out,"query_method","access-0 / IOCTL_STORAGE_QUERY_PROPERTY / controller SMART 0x02 only; no scope retry","",false); end(&out,'}');
    events(&out, "read_error_events", report->errors, report->error_count, report->frequency, false);
    events(&out, "slow_events", report->slow, report->slow_count, report->frequency, false);
    events(&out, "final_failed_ranges", report->failed_ranges, report->failed_range_count, report->frequency, true);
    begin(&out, "logical_region_map", '['); out.section = "logical_region_map";
    for (size_t index = 0; index < report->map_count; ++index) {
        const dp_scan_region *region = &report->map[index]; out.index = index; begin(&out, NULL, '{');
        integer(&out, "offset", region->offset, "bytes in selected scope"); integer(&out, "length", region->length, "bytes");
        field(&out, "state", map_state(region), "dominant observation; inspect byte counts for mixed bins", false);
        integer(&out, "read_bytes", region->good, "unique bytes"); integer(&out, "slow_read_bytes", region->slow, "subset of read bytes");
        integer(&out, "unreadable_bytes", region->unreadable, "unique bytes"); integer(&out, "unverified_bytes", region->unverified, "unique bytes");
        integer(&out, "unscanned_bytes", region->length - region->good - region->unreadable - region->unverified, "unique bytes");
        integer(&out, "slow_observations", region->slow_observations, "requests overlapping this map bin"); end(&out, '}');
    }
    end(&out, ']'); begin(&out, "health_comparison", '{'); out.section = "health"; out.index = 0;
    boolean(&out, "before_attempted", report->before.attempted); boolean(&out, "after_attempted", report->after.attempted);
    integer(&out, "before_windows_error", report->before.error, "code"); integer(&out, "after_windows_error", report->after.error, "code");
    field(&out, "before_state", report->before.attempted ? dp_health_state_name(report->before.state) : "not_attempted", "", false);
    field(&out, "after_state", report->after.attempted ? dp_health_state_name(report->after.state) : "not_attempted", "", false);
    integer(&out, "before_property_id", report->before.property, "Windows protocol query scope"); integer(&out, "after_property_id", report->after.property, "Windows protocol query scope");
    field(&out, "before_model", report->before.model[0] ? report->before.model : NULL, "", false);
    field(&out, "after_model", report->after.model[0] ? report->after.model : NULL, "", false);
    field(&out, "before_firmware", report->before.firmware[0] ? report->before.firmware : NULL, "", false);
    field(&out, "after_firmware", report->after.firmware[0] ? report->after.firmware : NULL, "", false);
    begin(&out, "fields", '['); out.section = "health_fields";
    for (size_t index = 0; index < DP_SCAN_HEALTH_FIELDS; ++index) {
        const dp_health_field *before = &report->before.fields[index], *after = &report->after.fields[index]; out.index = index;
        begin(&out, NULL, '{'); field(&out, "name", health_name(index), "", false);
        field(&out, "unit", before->unit ? before->unit : after->unit, "", false);
        field(&out, "before_state", report->before.attempted ? dp_health_state_name(before->state) : "not_attempted", "", false);
        field(&out, "after_state", report->after.attempted ? dp_health_state_name(after->state) : "not_attempted", "", false);
        field(&out, "before_raw", before->raw[0] ? before->raw : NULL, "exact decimal string", false);
        field(&out, "after_raw", after->raw[0] ? after->raw : NULL, "exact decimal string", false);
        field(&out, "before_value", before->value[0] ? before->value : NULL, before->unit ? before->unit : "", false);
        field(&out, "after_value", after->value[0] ? after->value : NULL, after->unit ? after->unit : "", false);
        field(&out, "comparison", health_trend(report, index), "correlation, not causation", false); end(&out, '}');
    }
    end(&out, ']'); end(&out, '}'); end(&out, '}'); if (out.json) { put(&out, "\n"); }
    if (out.failed) { buffer[0] = '\0'; return false; } *length = out.used; return true;
}

bool dp_scan_print(const dp_scan_report *report, FILE *stream)
{
    uint64_t processed = report->good_bytes + report->unreadable_bytes + report->unverified_bytes;
    (void)fprintf(stream, "DiskPulse %s | read-only scan | %s | Windows error %u\n%s\nScope: %s; offset %" PRIu64 "; length %" PRIu64 " bytes\n",
        DP_VERSION, dp_scan_status_name(report->status), report->error, report->message,
        report->options.by_drive ? "volume-relative" : "physical-device-relative", report->options.offset, report->options.length);
    if (report->options.by_drive) { (void)fprintf(stream, "Requested target: drive %c\n", (char)report->options.drive); }
    else { (void)fprintf(stream, "Requested target: disk %u\n", report->options.disk); }
    if (report->target.open_attempted) {
        char path[512];
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, report->target.path, -1, path, sizeof(path), NULL, NULL)) {
            (void)fprintf(stream, "Attempted device path: %s\n", path);
        } else { (void)fprintf(stream, "Attempted device path: unavailable\n"); }
    } else { (void)fprintf(stream, "Attempted device path: none\n"); }
    if (report->target.disk_resolved) { (void)fprintf(stream, "Resolved disk number: %u\n", report->target.disk); }
    else { (void)fprintf(stream, "Resolved disk number: unknown\n"); }
    if (report->target.number_verified) { (void)fprintf(stream, "Verified disk number: %u\n", report->target.disk); }
    else { (void)fprintf(stream, "Verified disk number: unknown\n"); }
    (void)fprintf(stream, "Identity verification state: %s\n", dp_scan_identity_name(report->target.identity_state));
    (void)fprintf(stream, "Model: %s; firmware: %s; bus: %s; initial read gates passed: %s; final identity verified: %s\n",
        report->target.metadata.model[0] ? report->target.metadata.model : "unavailable",
        report->target.metadata.firmware[0] ? report->target.metadata.firmware : "unavailable",
        report->target.metadata.bus[0] ? report->target.metadata.bus : "unavailable",
        report->target.verified ? "yes" : "no", report->end_identity_verified ? "yes" : "no");
    (void)fprintf(stream, "Attempted: %" PRIu64 " bytes; reported transferred: %" PRIu64 " (includes repeats/partials)\n"
        "Unique read: %" PRIu64 "; unreadable: %" PRIu64 "; unverified: %" PRIu64 "; unscanned: %" PRIu64 " bytes\n",
        report->attempted_bytes, report->transferred_bytes, report->good_bytes, report->unreadable_bytes, report->unverified_bytes,
        report->options.length >= processed ? report->options.length - processed : 0);
    if (report->options.length != 0) { (void)fprintf(stream, "Successful-read coverage: %.4f%%; processed: %.4f%% of requested range\n",
        100.0 * (double)report->good_bytes / (double)report->options.length, 100.0 * (double)processed / (double)report->options.length); }
    (void)fprintf(stream, "Elapsed: %.6f s; requests: %" PRIu64 "; errors: %" PRIu64 "; slow: %" PRIu64
        "; retries: %" PRIu64 "; splits: %" PRIu64 "; extra requests: %" PRIu64 "/%u\n",
        report->elapsed_seconds, report->requests, report->read_errors, report->slow_requests, report->retries, report->subdivisions,
        report->extra_requests, report->options.max_extra_requests);
    (void)fprintf(stream,"Initial read errors: %" PRIu64 "; consecutive %u; peak %u; limit %u (recovery does not reset)\n",
        report->initial_read_errors,report->consecutive_initial_errors,report->peak_consecutive_initial_errors,report->options.max_consecutive_errors);
    (void)fprintf(stream,"Temperature monitoring: %s; polls %" PRIu64 "; valid %" PRIu64 "; state %s; error %u; cleanup error %u\n",
        report->options.temperature_limit ? "enabled" : "disabled",report->temperature_polls,report->temperature_valid_samples,
        report->temperature_polls ? dp_health_state_name(report->temperature.state) : "not attempted",report->temperature.windows_error,report->temperature.cleanup_error);
    if (report->options.temperature_limit) {
        (void)fprintf(stream,"Temperature limit %u C; interval %u s; blocked reads/queries can delay checks.\n",report->options.temperature_limit,report->options.temperature_interval);
    }
    if (report->temperature_valid_samples) {
        (void)fprintf(stream,"Maximum monitored temperature: %.2f C; last poll +%.6f s\n",(double)report->maximum_temperature_kelvin-273.15,report->temperature_last_elapsed);
    }
    if (dp_health_temperature_valid(&report->temperature)) {
        (void)fprintf(stream,"Last monitored temperature: %.2f C (raw %u K)\n",(double)report->temperature.kelvin-273.15,(unsigned int)report->temperature.kelvin);
    }
    if (report->elapsed_seconds > 0) { (void)fprintf(stream, "Throughput (unique verified bytes): %.3f MB/s; %.3f MiB/s\n",
        (double)report->good_bytes / report->elapsed_seconds / 1000000.0, (double)report->good_bytes / report->elapsed_seconds / 1048576.0); }
    if (report->latency.count != 0 && report->frequency != 0) {
        double scale = 1000.0 / (double)report->frequency;
        (void)fprintf(stream, "Latency ms, %" PRIu64 " timed attempts: mean %.6f; min %.6f; max %.6f\n", report->latency.count, report->latency.sum_ticks / (double)report->latency.count * scale,
            (double)report->latency.minimum * scale, (double)report->latency.maximum * scale);
        const unsigned int ranks[] = {500,950,990,999}; const char *names[] = {"P50","P95","P99","P99.9"};
        for (size_t index = 0; index < 4; ++index) { uint64_t ticks; if (dp_scan_percentile(&report->latency, ranks[index], &ticks)) {
            (void)fprintf(stream, "%s upper estimate: %.6f ms; ", names[index], (double)ticks * scale); } }
        (void)fprintf(stream, "\nOver 1/10/100/1000 ms: %" PRIu64 "/%" PRIu64 "/%" PRIu64 "/%" PRIu64 "\n",
            report->latency.over_ms[0], report->latency.over_ms[1], report->latency.over_ms[2], report->latency.over_ms[3]);
    }
    for (size_t index = 0; index <= report->options.threshold_count; ++index) {
        if (index < report->options.threshold_count) { (void)fprintf(stream, "Histogram bucket <= %u ms: ", report->options.thresholds[index]); }
        else { (void)fprintf(stream, "Histogram overflow bucket: "); }
        (void)fprintf(stream, "%" PRIu64 "\n", report->latency.display[index]);
    }
    (void)fprintf(stream, "UTC anchor: %s; slow-event timestamps are elapsed seconds from this anchor.\n", report->started_utc);
    for (size_t index = 0; index < report->slow_count; ++index) {
        const dp_scan_event *event = &report->slow[index];
        (void)fprintf(stream, "Slow +%.6f s offset %" PRIu64 " length %" PRIu64 ", %.3f ms, error %u\n", event->elapsed_seconds,
            event->offset, event->length, report->frequency ? (double)event->latency_ticks * 1000.0 / (double)report->frequency : 0, event->error);
    }
    for (size_t index = 0; index < report->error_count; ++index) {
        const dp_scan_event *event = &report->errors[index];
        (void)fprintf(stream, "Read error +%.6f s offset %" PRIu64 " length %" PRIu64 ", error %u (%s)\n",
            event->elapsed_seconds, event->offset, event->length, event->error, dp_scan_error_name(event->kind));
    }
    for (size_t index = 0; index < report->failed_range_count; ++index) {
        const dp_scan_event *event = &report->failed_ranges[index];
        (void)fprintf(stream, "Final range offset %" PRIu64 " length %" PRIu64 ": %s, error %u\n", event->offset, event->length, region_name(event->region_state), event->error);
    }
    (void)fprintf(stream, "Map: %zu bins; record drops errors/slow/final-ranges: %" PRIu64 "/%" PRIu64 "/%" PRIu64 "\n",
        report->map_count, report->dropped_errors, report->dropped_slow, report->dropped_ranges);
    for (size_t index = 0; index < report->map_count; ++index) {
        (void)fprintf(stream, "Map %zu offset %" PRIu64 " length %" PRIu64 ": %s\n", index,
            report->map[index].offset, report->map[index].length, map_state(&report->map[index]));
    }
    (void)fprintf(stream, "SMART before/after: %s / %s (errors %u/%u)\n", report->before.attempted ? dp_health_state_name(report->before.state) : "not attempted",
        report->after.attempted ? dp_health_state_name(report->after.state) : "not attempted", report->before.error, report->after.error);
    for (size_t index = 0; index < DP_SCAN_HEALTH_FIELDS; ++index) {
        (void)fprintf(stream, "  %s: raw %s -> %s; values %s -> %s %s; %s\n", health_name(index),
            report->before.fields[index].raw[0] ? report->before.fields[index].raw : "unavailable",
            report->after.fields[index].raw[0] ? report->after.fields[index].raw : "unavailable",
            report->before.fields[index].value[0] ? report->before.fields[index].value : "unavailable",
            report->after.fields[index].value[0] ? report->after.fields[index].value : "unavailable",
            report->before.fields[index].unit ? report->before.fields[index].unit : "", health_trend(report, index));
    }
    (void)fprintf(stream, "Raw scan writes: 0; benchmark files: 0; raw handle cleanup: %s (opened %u, closed %u, Windows error %u)\nLimitations: %s\n",
        dp_scan_cleanup_name(report->cleanup.state), report->cleanup.opened, report->cleanup.closed, report->cleanup.windows_error, limitations);
    return fflush(stream) == 0 && ferror(stream) == 0;
}
