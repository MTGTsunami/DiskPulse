#include "health.h"
#include <inttypes.h>
#include <stdarg.h>
#include <string.h>

static const char *health_limitations = "Query-only snapshot; not a surface scan or proof that every sector/NAND block works. "
    "No reported warnings is not a guarantee of health. Manufacturer endurance is not failure probability. "
    "Data-unit byte products are rounded-up quantized values, not exact transferred bytes; raw zero data units means not reported. "
    "Error-log counts include command errors, not only media errors; error entries are controller-wide and bounded to the newest eight. "
    "LBA applicability is conservative and is not verified against namespace capacity. ATA/SATA SMART and vendor bridge pass-through are deferred. "
    "Access 0 only; no elevation or privilege fallback; retain-asynchronous-event requested; drivers may still log queries or wake devices.";

typedef struct health_writer { char *data; size_t capacity, used; bool failed; } health_writer;
static bool decimal_text(const char *text)
{
    const char *p = text;
    if (*p == '-') { ++p; }
    if (*p < '0' || *p > '9') { return false; }
    while (*p >= '0' && *p <= '9') { ++p; }
    if (*p == '.') { ++p; if (*p < '0' || *p > '9') { return false; } while (*p >= '0' && *p <= '9') { ++p; } }
    return *p == '\0';
}
static void append(health_writer *out, const char *format, ...)
{
    va_list arguments; int length;
    if (out->failed) { return; }
    va_start(arguments, format); length = vsnprintf(out->data + out->used, out->capacity - out->used, format, arguments); va_end(arguments);
    if (length < 0 || (size_t)length >= out->capacity - out->used) { out->failed = true; return; }
    out->used += (size_t)length;
}
static void quoted(health_writer *out, const char *text, bool json)
{
    if (text == NULL) { append(out, json ? "null" : "\"\""); return; }
    append(out, "\"");
    if (!json) {
        const char *first = text; while (*first == ' ') { ++first; }
        if (*first != '\0' && strchr("=+-@\r\n\t", *first) != NULL && !decimal_text(text)) { append(out, "'"); }
    }
    for (const unsigned char *p = (const unsigned char *)text; *p != 0; ++p) {
        if (json) {
            if (*p == '"' || *p == '\\') { append(out, "\\%c", (int)*p); }
            else if (*p < 32) { append(out, "\\u%04x", (unsigned int)*p); }
            else { append(out, "%c", (int)*p); }
        } else { if (*p == '"') { append(out, "\""); } append(out, "%c", (int)*p); }
    }
    append(out, "\"");
}
static void json_string(health_writer *out, const char *key, const char *value)
{
    quoted(out, key, true); append(out, ":"); quoted(out, value, true);
}
static void json_query(health_writer *out, const char *key, const dp_health_query *query)
{
    quoted(out, key, true); append(out, ":{"); json_string(out, "state", dp_health_state_name(query->state));
    append(out, ",\"attempted\":%s,\"windows_error\":%u,\"adapter_attempt_error\":%u,\"property_id\":%u}",
        query->attempted ? "true" : "false", query->windows_error, query->adapter_error, query->property);
}
static void decimal64(char text[32], uint64_t number) { (void)snprintf(text, 32, "%" PRIu64, number); }

static void json_device(health_writer *out, const dp_health_device *device)
{
    append(out, "{\"disk_number\":%u,\"number_verified\":%s,", device->metadata.number, device->number_verified ? "true" : "false");
    if (device->number_verified) { append(out, "\"reported_partition_number\":%u,", device->reported_partition_number); }
    else { append(out, "\"reported_partition_number\":null,"); }
    json_string(out, "model", device->metadata.model[0] ? device->metadata.model : NULL); append(out, ",");
    json_string(out, "firmware", device->metadata.firmware[0] ? device->metadata.firmware : NULL); append(out, ",");
    json_string(out, "bus", device->metadata.bus[0] ? device->metadata.bus : NULL); append(out, ",");
    json_string(out, "scope", device->scope); append(out, ",");
    json_string(out, "access_state", dp_health_state_name(device->access_state));
    append(out, ",\"access_error\":%u,\"metadata_error\":%u,\"cleanup_error\":%u,", device->access_error, device->metadata.query_error, device->cleanup_error);
    json_string(out, "query_method", "IOCTL_STORAGE_QUERY_PROPERTY / NVMe protocol-specific Identify or Get Log Page; access=0");
    append(out, ",\"queries\":{");
    json_query(out, "identify_controller", &device->identity_query); append(out, ",");
    json_query(out, "smart_log_02", &device->smart_query); append(out, ",");
    json_query(out, "error_log_01", &device->error_query); append(out, "},\"capabilities\":{");
    if (device->identity.valid) {
        append(out, "\"identify_valid\":true,\"nvme_version_raw\":%u,\"elpe_raw\":%u,\"supported_error_log_entries\":%u,\"error_log_capacity\":%u,\"namespace_smart\":%s,\"thermal_management\":%s,",
            device->identity.version, (unsigned int)device->identity.elpe_raw, (unsigned int)device->identity.error_entries, (unsigned int)device->identity.error_entries,
            device->identity.namespace_smart ? "true" : "false", device->identity.thermal_management ? "true" : "false");
        append(out, "\"warning_temperature_kelvin_raw\":%u,\"critical_temperature_kelvin_raw\":%u},",
            (unsigned int)device->identity.warning_temperature, (unsigned int)device->identity.critical_temperature);
    } else {
        append(out, "\"identify_valid\":false,\"nvme_version_raw\":null,\"elpe_raw\":null,\"supported_error_log_entries\":null,\"error_log_capacity\":null,\"namespace_smart\":null,\"thermal_management\":null,\"warning_temperature_kelvin_raw\":null,\"critical_temperature_kelvin_raw\":null},");
    }
    json_string(out, "assessment", dp_health_assessment_name(device->assessment)); append(out, ",");
    json_string(out, "assessment_reasons", device->reasons); append(out, ",\"fields\":[");
    for (size_t index = 0; index < device->field_count; ++index) {
        const dp_health_field *field = &device->fields[index];
        if (index != 0) { append(out, ","); } append(out, "{");
        json_string(out, "name", field->name); append(out, ",");
        json_string(out, "raw", field->raw[0] ? field->raw : NULL); append(out, ",");
        json_string(out, "value", field->value[0] ? field->value : NULL); append(out, ",");
        json_string(out, "unit", field->unit); append(out, ",");
        json_string(out, "state", dp_health_state_name(field->state)); append(out, "}");
    }
    append(out, "],\"error_entries\":[");
    for (size_t index = 0; index < device->error_count; ++index) {
        const dp_nvme_error *entry = &device->errors[index]; char number[32];
        if (index != 0) { append(out, ","); }
        append(out, "{\"index\":%zu,\"valid\":%s,", index, entry->valid ? "true" : "false");
        decimal64(number, entry->count); json_string(out, "error_count", number);
        if (entry->valid) {
            append(out, ",\"status_raw\":%u,\"status_code\":%u,\"status_code_type\":%u,\"namespace_id_raw\":%u,",
                (unsigned int)entry->status, (unsigned int)entry->status_code, (unsigned int)entry->status_type, entry->namespace_id);
        } else { append(out, ",\"status_raw\":null,\"status_code\":null,\"status_code_type\":null,\"namespace_id_raw\":null,"); }
        if (entry->valid) {
            append(out, "\"submission_queue_id_raw\":%u,\"command_id_raw\":%u,\"parameter_error_location_raw\":%u,",
                (unsigned int)entry->submission_queue_id, (unsigned int)entry->command_id, (unsigned int)entry->parameter_error_location_raw);
        } else { append(out, "\"submission_queue_id_raw\":null,\"command_id_raw\":null,\"parameter_error_location_raw\":null,"); }
        decimal64(number, entry->namespace_id); json_string(out, "namespace_id", entry->valid && entry->namespace_valid ? number : NULL); append(out, ",");
        json_string(out, "status_description", entry->valid ? dp_nvme_status_description(entry->status_type, entry->status_code) : NULL); append(out, ",");
        decimal64(number, entry->raw_lba); json_string(out, "lba_raw", entry->valid ? number : NULL); append(out, ",");
        json_string(out, "lba", entry->valid && entry->lba_applicable ? number : NULL); append(out, ",");
        json_string(out, "lba_state", !entry->valid ? "unused_entry" : (entry->lba_applicable ? "reported_applicable_not_range_verified" : "unknown_applicability"));
        append(out, "}");
    }
    append(out, "]}");
}

static void csv_row(health_writer *out, const char *disk, const char *section, const char *name,
                     const char *raw, const char *value, const char *unit, const char *state, const char *scope)
{
    const char *columns[] = {disk, section, name, raw, value, unit, state, scope};
    for (size_t index = 0; index < 8; ++index) {
        if (index != 0) { append(out, ","); } quoted(out, columns[index], false);
    }
    append(out, "\r\n");
}
static void csv_query(health_writer *out, const char *disk, const char *name, const dp_health_query *query, const char *scope)
{
    char error[32], property[32], adapter_error[32];
    decimal64(error, query->windows_error); decimal64(property, query->property); decimal64(adapter_error, query->adapter_error);
    csv_row(out, disk, "query", name, property, error, "raw=property ID; value=Windows error", dp_health_state_name(query->state), scope);
    csv_row(out, disk, "query_attempted", name, NULL, query->attempted ? "true" : "false", "boolean", "available", scope);
    csv_row(out, disk, "adapter_attempt_error", name, adapter_error, adapter_error, "Windows error", dp_health_state_name(query->state), scope);
}

bool dp_health_serialize(const dp_health_report *report, dp_output_format format, char *buffer, size_t capacity, size_t *length)
{
    health_writer out = {buffer, capacity, 0, false};
    if (report == NULL || buffer == NULL || capacity == 0 || length == NULL || report->device_count > DP_MAX_DISKS ||
        (format != DP_OUTPUT_JSON && format != DP_OUTPUT_CSV)) { return false; }
    *length = 0; buffer[0] = '\0';
    for (size_t index = 0; index < report->device_count; ++index) {
        if (report->devices[index].field_count > DP_HEALTH_MAX_FIELDS || report->devices[index].error_count > DP_HEALTH_ERROR_ENTRIES) { return false; }
    }
    if (format == DP_OUTPUT_JSON) {
        append(&out, "{"); json_string(&out, "version", DP_VERSION);
        append(&out, ",\"mode\":\"health\",\"schema_version\":1,\"query_write_bytes\":0,\"benchmark_file_created\":false,\"serial_numbers_excluded\":true,\"exit_code\":%d,", report->exit_code);
        json_string(&out, "selection", report->options.all_disks ? "all-disks" : (report->options.by_drive ? "drive" : "disk"));
        if (report->options.by_drive) { append(&out, ",\"drive\":\"%c\"", (int)report->options.drive); }
        if (!report->options.by_drive && !report->options.all_disks) { append(&out, ",\"requested_disk\":%u", report->options.disk); }
        append(&out, ","); json_string(&out, "selection_state", dp_health_state_name(report->selection_state));
        append(&out, ",\"selection_error\":%u,\"truncated\":%s,", report->selection_error, report->truncated ? "true" : "false");
        json_string(&out, "limitations", health_limitations); append(&out, ",\"devices\":[");
        for (size_t index = 0; index < report->device_count; ++index) { if (index != 0) { append(&out, ","); } json_device(&out, &report->devices[index]); }
        append(&out, "]}\n");
    } else {
        char number[32];
        append(&out, "disk,section,field,raw,value,unit,state,scope\r\n");
        csv_row(&out, "", "run", "version", NULL, DP_VERSION, "", "available", "health");
        csv_row(&out, "", "run", "limitations", NULL, health_limitations, "", "available", "health");
        csv_row(&out, "", "run", "query_write_bytes", "0", "0", "bytes", "available", "health");
        csv_row(&out, "", "run", "benchmark_file_created", "false", "false", "boolean", "available", "health");
        decimal64(number, (uint64_t)report->exit_code); csv_row(&out, "", "run", "exit_code", number, number, "code", "available", "health");
        decimal64(number, report->selection_error); csv_row(&out, "", "run", "selection", NULL, number, "Windows error", dp_health_state_name(report->selection_state),
            report->options.all_disks ? "all-disks" : (report->options.by_drive ? "drive" : "disk"));
        csv_row(&out, "", "run", "truncated", NULL, report->truncated ? "true" : "false", "boolean", "available", "health");
        if (report->options.by_drive) {
            char drive[] = {(char)report->options.drive, '\0'};
            csv_row(&out, "", "run", "requested_drive", NULL, drive, "letter", "available", "health");
        } else if (!report->options.all_disks) {
            decimal64(number, report->options.disk); csv_row(&out, "", "run", "requested_disk", number, number, "number", "available", "health");
        }
        for (size_t index = 0; index < report->device_count; ++index) {
            const dp_health_device *device = &report->devices[index]; char disk[32];
            decimal64(disk, device->metadata.number);
            csv_row(&out, disk, "identity", "model", NULL, device->metadata.model, "", device->metadata.metadata_available ? "available" : "unavailable", device->scope);
            csv_row(&out, disk, "identity", "firmware", NULL, device->metadata.firmware, "", device->metadata.metadata_available ? "available" : "unavailable", device->scope);
            csv_row(&out, disk, "identity", "bus", NULL, device->metadata.bus, "", device->metadata.metadata_available ? "available" : "unavailable", device->scope);
            decimal64(number, device->access_error); csv_row(&out, disk, "query", "access", "0", number, "Windows error; desired access 0", dp_health_state_name(device->access_state), device->scope);
            decimal64(number, device->metadata.query_error); csv_row(&out, disk, "query", "metadata_error", number, number, "Windows error", "available", device->scope);
            decimal64(number, device->cleanup_error); csv_row(&out, disk, "query", "cleanup_error", number, number, "Windows error closing health device handle", "available", device->scope);
            csv_row(&out, disk, "identity", "number_verified", NULL, device->number_verified ? "true" : "false", "boolean", "available", device->scope);
            decimal64(number, device->reported_partition_number); csv_row(&out, disk, "identity", "reported_partition_number", device->number_verified ? number : NULL,
                device->number_verified ? number : NULL, "Windows partition number", device->number_verified ? "available" : "unavailable", device->scope);
            const char *cap_state = device->identity.valid ? "available" : "unavailable";
            decimal64(number, device->identity.version); csv_row(&out, disk, "capabilities", "nvme_version_raw", device->identity.valid ? number : NULL,
                device->identity.valid ? number : NULL, "NVMe version register", cap_state, "controller");
            decimal64(number, device->identity.error_entries); csv_row(&out, disk, "capabilities", "error_log_capacity", device->identity.valid ? number : NULL,
                device->identity.valid ? number : NULL, "entries", cap_state, "controller");
            csv_row(&out, disk, "capabilities", "supported_error_log_entries", NULL, device->identity.valid ? number : NULL, "entries; ELPE + 1", cap_state, "controller");
            decimal64(number, device->identity.elpe_raw); csv_row(&out, disk, "capabilities", "elpe_raw", device->identity.valid ? number : NULL,
                device->identity.valid ? number : NULL, "zero-based maximum index", cap_state, "controller");
            csv_row(&out, disk, "capabilities", "thermal_management", NULL, device->identity.valid ? (device->identity.thermal_management ? "true" : "false") : NULL,
                "boolean", cap_state, "controller");
            csv_row(&out, disk, "capabilities", "namespace_smart", NULL, device->identity.valid ? (device->identity.namespace_smart ? "true" : "false") : NULL,
                "boolean", cap_state, "controller");
            decimal64(number, device->identity.warning_temperature); csv_row(&out, disk, "capabilities", "warning_temperature_kelvin_raw", device->identity.valid ? number : NULL,
                device->identity.valid && device->identity.warning_temperature != 0 && device->identity.warning_temperature != UINT16_MAX ? number : NULL, "Kelvin; zero=not reported", cap_state, "controller");
            decimal64(number, device->identity.critical_temperature); csv_row(&out, disk, "capabilities", "critical_temperature_kelvin_raw", device->identity.valid ? number : NULL,
                device->identity.valid && device->identity.critical_temperature != 0 && device->identity.critical_temperature != UINT16_MAX ? number : NULL, "Kelvin; zero=not reported", cap_state, "controller");
            csv_row(&out, disk, "query", "method", NULL, "IOCTL_STORAGE_QUERY_PROPERTY", "", "available", device->scope);
            csv_query(&out, disk, "identify_controller", &device->identity_query, "controller");
            csv_query(&out, disk, "smart_log_02", &device->smart_query, device->scope);
            csv_query(&out, disk, "error_log_01", &device->error_query, "controller");
            csv_row(&out, disk, "assessment", "category", NULL, dp_health_assessment_name(device->assessment), "", "rule_based", device->scope);
            csv_row(&out, disk, "assessment", "reasons", NULL, device->reasons, "", "rule_based", device->scope);
            for (size_t field = 0; field < device->field_count; ++field) {
                const dp_health_field *item = &device->fields[field];
                csv_row(&out, disk, "smart", item->name, item->raw, item->value, item->unit, dp_health_state_name(item->state), device->scope);
            }
            for (size_t entry = 0; entry < device->error_count; ++entry) {
                const dp_nvme_error *item = &device->errors[entry]; char section[64], raw[32];
                (void)snprintf(section, sizeof(section), "error_entry_%zu", entry);
                decimal64(number, item->count); csv_row(&out, disk, section, "error_count", number, number, "count", item->valid ? "available" : "unused_entry", "controller");
                decimal64(number, item->status); csv_row(&out, disk, section, "status_raw", number, item->valid ? number : NULL, "NVMe completion status", item->valid ? "available" : "unused_entry", "controller");
                decimal64(number, item->submission_queue_id); csv_row(&out, disk, section, "submission_queue_id_raw", item->valid ? number : NULL, item->valid ? number : NULL, "raw; 65535=unavailable", item->valid ? "available" : "unused_entry", "controller");
                decimal64(number, item->command_id); csv_row(&out, disk, section, "command_id_raw", item->valid ? number : NULL, item->valid ? number : NULL, "raw; 65535=unavailable", item->valid ? "available" : "unused_entry", "controller");
                decimal64(number, item->parameter_error_location_raw); csv_row(&out, disk, section, "parameter_error_location_raw", item->valid ? number : NULL, item->valid ? number : NULL, "raw; 65535=unavailable", item->valid ? "available" : "unused_entry", "controller");
                decimal64(number, item->status_code); csv_row(&out, disk, section, "status_code", number, item->valid ? number : NULL, "code", item->valid ? "available" : "unused_entry", "controller");
                decimal64(number, item->status_type); csv_row(&out, disk, section, "status_code_type", number, item->valid ? number : NULL, "type", item->valid ? "available" : "unused_entry", "controller");
                csv_row(&out, disk, section, "status_description", NULL, item->valid ? dp_nvme_status_description(item->status_type, item->status_code) : NULL,
                    "", item->valid ? "available" : "unused_entry", "controller");
                decimal64(number, item->namespace_id); csv_row(&out, disk, section, "namespace_id", number, item->valid && item->namespace_valid ? number : NULL, "ID", item->namespace_valid ? "available" : "unavailable", "controller");
                decimal64(raw, item->raw_lba); csv_row(&out, disk, section, "lba", item->valid ? raw : NULL, item->lba_applicable ? raw : NULL,
                    "logical block address", item->lba_applicable ? "reported_applicable_not_range_verified" : "unknown_applicability", "controller");
            }
        }
    }
    if (out.failed) { buffer[0] = '\0'; return false; }
    *length = out.used; return true;
}

bool dp_health_print(const dp_health_report *report, FILE *stream)
{
    (void)fprintf(stream, "DiskPulse %s - query-only storage health\nSelection: %s; Windows error: %u; devices: %zu%s\n",
        DP_VERSION, dp_health_state_name(report->selection_state), report->selection_error, report->device_count, report->truncated ? " (truncated)" : "");
    for (size_t index = 0; index < report->device_count; ++index) {
        const dp_health_device *device = &report->devices[index];
        (void)fprintf(stream, "\nDisk %u | %s | firmware %s | bus %s\nScope: %s\nAssessment: %s\nReasons: %s\n",
            device->metadata.number, device->metadata.model[0] ? device->metadata.model : "model unavailable",
            device->metadata.firmware[0] ? device->metadata.firmware : "unavailable", device->metadata.bus[0] ? device->metadata.bus : "unavailable",
            device->scope, dp_health_assessment_name(device->assessment), device->reasons);
        if (device->identity.valid) {
            (void)fprintf(stream, "Identify: version raw 0x%08x; ELPE raw %u (zero-based); supported error-log entries %u; warning/critical thresholds %u/%u K (zero=not reported); HCTM %s\n",
                device->identity.version, (unsigned int)device->identity.elpe_raw, (unsigned int)device->identity.error_entries,
                (unsigned int)device->identity.warning_temperature, (unsigned int)device->identity.critical_temperature,
                device->identity.thermal_management ? "supported" : "not advertised");
        }
        (void)fprintf(stream, "Method: IOCTL_STORAGE_QUERY_PROPERTY; desired access 0; number verified: %s\n"
            "  Identify: %s (error %u); SMART: %s (error %u, property %u, adapter error %u); error log: %s (error %u)\n",
            device->number_verified ? "yes" : "no", dp_health_state_name(device->identity_query.state), device->identity_query.windows_error,
            dp_health_state_name(device->smart_query.state), device->smart_query.windows_error, device->smart_query.property,
            device->smart_query.adapter_error, dp_health_state_name(device->error_query.state), device->error_query.windows_error);
        (void)fprintf(stream, "  Health device-handle cleanup error: %u\n", device->cleanup_error);
        for (size_t field = 0; field < device->field_count; ++field) {
            const dp_health_field *item = &device->fields[field];
            (void)fprintf(stream, "  %s: %s %s [%s]; raw=%s\n", item->name, item->value[0] ? item->value : "unavailable",
                item->unit, dp_health_state_name(item->state), item->raw[0] ? item->raw : "unavailable");
        }
        for (size_t entry = 0; entry < device->error_count; ++entry) {
            const dp_nvme_error *item = &device->errors[entry];
            if (!item->valid) { (void)fprintf(stream, "  Error entry %zu: unused (error count 0)\n", entry); continue; }
            (void)fprintf(stream, "  Error entry %zu: count=%" PRIu64 ", status=0x%04x (type %u, code %u), namespace_raw=%u, LBA_raw=%" PRIu64 " (%s)\n",
                entry, item->count, (unsigned int)item->status, (unsigned int)item->status_type, (unsigned int)item->status_code,
                item->namespace_id, item->raw_lba, item->lba_applicable ? "reported applicable; range not verified" : "applicability unknown");
            (void)fprintf(stream, "    Status: %s\n", dp_nvme_status_description(item->status_type, item->status_code));
            (void)fprintf(stream, "    SQID raw %u; command ID raw %u; parameter error location raw 0x%04x (65535=unavailable; no command-origin attribution)\n",
                (unsigned int)item->submission_queue_id, (unsigned int)item->command_id, (unsigned int)item->parameter_error_location_raw);
        }
    }
    (void)fprintf(stream, "\nHealth-query write bytes: 0; benchmark files created: 0.\nLimitations: %s\n", health_limitations);
    return fflush(stream) == 0 && ferror(stream) == 0;
}
