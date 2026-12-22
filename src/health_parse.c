#include "health.h"
#include "nvme_compat.h"
#include <inttypes.h>
#include <string.h>

/* A poll is usable only when data, identity and handle cleanup all succeeded. */
bool dp_health_temperature_valid(const dp_health_temperature *result)
{
    return result != NULL && result->state==DP_HEALTH_AVAILABLE && result->identity_verified && result->value_reported &&
        result->windows_error==0 && result->cleanup_error==0 && result->kelvin!=0 && result->kelvin!=UINT16_MAX;
}
static uint16_t le16(const unsigned char *p) { return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8)); }
static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t le64(const unsigned char *p) { return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32); }

void dp_u128_decode(const unsigned char bytes[16], dp_u128 *number)
{
    for (size_t index = 0; index < 4; ++index) { number->words[index] = le32(bytes + index * 4); }
}
bool dp_u128_zero(const dp_u128 *number)
{
    return (number->words[0] | number->words[1] | number->words[2] | number->words[3]) == 0;
}
bool dp_u128_format(const dp_u128 *number, uint32_t factor, char *text, size_t capacity)
{
    uint32_t words[5] = {0};
    uint64_t carry = 0;
    char reverse[50];
    size_t digits = 0;
    bool nonzero;
    if (number == NULL || text == NULL || capacity == 0) { return false; }
    text[0] = '\0';
    /* 128-bit * 32-bit fits five limbs; uint64 holds each limb product+carry. */
    for (size_t index = 0; index < 4; ++index) {
        uint64_t product = (uint64_t)number->words[index] * factor + carry;
        words[index] = (uint32_t)product; carry = product >> 32;
    }
    words[4] = (uint32_t)carry;
    do {
        uint64_t remainder = 0;
        nonzero = false;
        for (size_t index = 5; index-- != 0;) {
            uint64_t dividend = (remainder << 32) | words[index];
            words[index] = (uint32_t)(dividend / 10); remainder = dividend % 10;
            nonzero = nonzero || words[index] != 0;
        }
        if (digits == sizeof(reverse)) { return false; }
        reverse[digits++] = (char)('0' + remainder);
    } while (nonzero);
    if (digits + 1 > capacity) { return false; }
    for (size_t index = 0; index < digits; ++index) { text[index] = reverse[digits - index - 1]; }
    text[digits] = '\0';
    return true;
}

static bool operation_parameters(dp_health_operation operation, DWORD *type, DWORD *value, DWORD *length)
{
    switch (operation) {
    case DP_HEALTH_IDENTIFY: *type = NVMeDataTypeIdentify; *value = 1; *length = 4096; return true;
    case DP_HEALTH_SMART: *type = NVMeDataTypeLogPage; *value = 2; *length = 512; return true;
    case DP_HEALTH_ERRORS: *type = NVMeDataTypeLogPage; *value = 1; *length = 512; return true;
    default: return false;
    }
}

bool dp_health_build_query(dp_health_operation operation, uint32_t property, unsigned char *buffer, size_t capacity, size_t *length)
{
    STORAGE_PROTOCOL_SPECIFIC_DATA protocol = {0};
    DWORD header[2] = {property, PropertyStandardQuery};
    DWORD type, value, bytes;
    if (buffer == NULL || length == NULL ||
        (property != StorageAdapterProtocolSpecificProperty && property != StorageDeviceProtocolSpecificProperty) ||
        !operation_parameters(operation, &type, &value, &bytes) || capacity < 48 + (size_t)bytes ||
        (operation != DP_HEALTH_SMART && property != StorageAdapterProtocolSpecificProperty)) { return false; }
    *length = 48 + (size_t)bytes;
    memset(buffer, 0, *length);
    protocol.ProtocolType = ProtocolTypeNvme; protocol.DataType = type;
    protocol.ProtocolDataRequestValue = value;
    protocol.ProtocolDataOffset = sizeof(protocol); protocol.ProtocolDataLength = bytes;
    /* Retain asynchronous event: query logs without requesting acknowledgement.
     * The Windows subvalue bit is bit 0, not the command CDW10 bit 15. */
    protocol.ProtocolDataRequestSubValue4 = operation == DP_HEALTH_IDENTIFY ? 0 : 1;
    memcpy(buffer, header, sizeof(header));
    memcpy(buffer + 8, &protocol, sizeof(protocol));
    return true;
}

bool dp_health_protocol_payload(const void *buffer, size_t capacity, size_t returned,
                                dp_health_operation operation, const unsigned char **payload, size_t *length)
{
    STORAGE_PROTOCOL_DATA_DESCRIPTOR descriptor;
    DWORD type, value, bytes;
    size_t offset;
    if (payload != NULL) { *payload = NULL; } if (length != NULL) { *length = 0; }
    if (buffer == NULL || payload == NULL || length == NULL || returned > capacity || returned < sizeof(descriptor) ||
        !operation_parameters(operation, &type, &value, &bytes)) { return false; }
    memcpy(&descriptor, buffer, sizeof(descriptor));
    const STORAGE_PROTOCOL_SPECIFIC_DATA *p = &descriptor.ProtocolSpecificData;
    if (descriptor.Version != sizeof(descriptor) || descriptor.Size != sizeof(descriptor) ||
        p->ProtocolType != ProtocolTypeNvme || p->DataType != type || p->ProtocolDataRequestValue != value ||
        p->ProtocolDataOffset < sizeof(*p) || p->ProtocolDataOffset % 4 != 0 ||
        p->ProtocolDataLength != bytes || (size_t)p->ProtocolDataOffset > returned - 8) { return false; }
    offset = 8 + (size_t)p->ProtocolDataOffset;
    if ((size_t)bytes > returned - offset) { return false; }
    *payload = (const unsigned char *)buffer + offset; *length = bytes;
    return true;
}

static void ascii_field(const unsigned char *source, size_t length, char *destination)
{
    while (length != 0 && (source[length - 1] == ' ' || source[length - 1] == 0)) { --length; }
    for (size_t index = 0; index < length; ++index) {
        unsigned char ch = source[index]; destination[index] = ch >= 32 && ch <= 126 ? (char)ch : '?';
    }
    destination[length] = '\0';
}

bool dp_health_parse_identify(const unsigned char *data, size_t length, dp_nvme_identity *identity)
{
    dp_nvme_identity parsed = {0};
    if (identity != NULL) { memset(identity, 0, sizeof(*identity)); }
    if (data == NULL || identity == NULL || length != 4096 || le16(data) == 0 || le16(data) == UINT16_MAX || le32(data + 516) == 0) { return false; }
    ascii_field(data + 24, 40, parsed.model); ascii_field(data + 64, 8, parsed.firmware);
    if (parsed.model[0] == '\0') { return false; }
    parsed.version = le32(data + 80);
    parsed.elpe_raw = data[262];
    parsed.error_entries = (uint16_t)((uint16_t)parsed.elpe_raw + 1);
    parsed.warning_temperature = le16(data + 266); parsed.critical_temperature = le16(data + 268);
    parsed.thermal_management = (le16(data + 322) & 1) != 0;
    parsed.namespace_smart = (data[261] & 1) != 0;
    parsed.valid = true; *identity = parsed;
    return true;
}

static dp_health_field *field(dp_health_device *device, const char *name, const char *unit, dp_health_state state)
{
    dp_health_field *result;
    if (device->field_count >= DP_HEALTH_MAX_FIELDS) { return NULL; }
    result = &device->fields[device->field_count++]; memset(result, 0, sizeof(*result));
    (void)snprintf(result->name, sizeof(result->name), "%s", name);
    result->unit = unit; result->state = state;
    return result;
}

static void scalar(dp_health_device *device, const char *name, uint64_t raw, const char *unit, dp_health_state state)
{
    dp_health_field *result = field(device, name, unit, state);
    if (result == NULL) { return; }
    (void)snprintf(result->raw, sizeof(result->raw), "%" PRIu64, raw);
    if (state == DP_HEALTH_AVAILABLE) { memmove(result->value, result->raw, sizeof(result->value)); }
}

static void temperature(dp_health_device *device, const char *name, uint16_t kelvin)
{
    dp_health_state state = kelvin == 0 ? DP_HEALTH_NOT_REPORTED : (kelvin == UINT16_MAX ? DP_HEALTH_INVALID : DP_HEALTH_AVAILABLE);
    dp_health_field *result = field(device, name, "Celsius (raw: Kelvin)", state);
    if (result == NULL) { return; }
    (void)snprintf(result->raw, sizeof(result->raw), "%u", (unsigned int)kelvin);
    if (state == DP_HEALTH_AVAILABLE) { (void)snprintf(result->value, sizeof(result->value), "%.2f", (double)kelvin - 273.15); }
}

static void reason(dp_health_device *device, const char *text)
{
    size_t used = strlen(device->reasons);
    if (used < sizeof(device->reasons)) {
        (void)snprintf(device->reasons + used, sizeof(device->reasons) - used, "%s%s", used != 0 ? "; " : "", text);
    }
}

bool dp_health_parse_smart(const unsigned char *data, size_t length, dp_health_device *device)
{
    static const unsigned char zero[512] = {0};
    static const char *counters[] = {"data_units_read", "data_units_written", "host_read_commands", "host_write_commands",
        "controller_busy_time", "power_cycles", "power_on_hours", "unsafe_shutdowns", "media_integrity_errors", "error_log_entries"};
    static const char *warnings[] = {"spare_below_threshold", "temperature_threshold", "reliability_degraded", "media_read_only",
        "volatile_backup_failed", "persistent_memory_region_unreliable_or_read_only", "reserved_warning_bit_6", "reserved_warning_bit_7"};
    dp_u128 numbers[10] = {0};
    bool valid = data != NULL && length == 512;
    bool all_ff = true;
    if (device == NULL) { return false; }
    if (valid) { for (size_t index = 0; index < 512; ++index) { if (data[index] != 255) { all_ff = false; break; } } }
    if (valid && (memcmp(data, zero, 512) == 0 || all_ff)) { valid = false; }
    if (!valid) { data = zero; }
    device->field_count = 0; device->reasons[0] = '\0';
    uint8_t warning = data[0], known_mask = device->identity.valid && device->identity.version >= 0x00010400 ? 0x3f : 0x1f;
    uint16_t composite = le16(data + 1);
    scalar(device, "critical_warning", warning, "bitmask", DP_HEALTH_AVAILABLE);
    for (size_t index = 0; index < 8; ++index) {
        scalar(device, warnings[index], (warning >> index) & 1U, "bit",
            (known_mask & (1U << index)) != 0 ? DP_HEALTH_AVAILABLE : DP_HEALTH_UNKNOWN);
    }
    scalar(device, "unrecognized_warning_bits", warning & (uint8_t)~known_mask, "bitmask", DP_HEALTH_AVAILABLE);
    temperature(device, "composite_temperature", composite);
    scalar(device, "available_spare", data[3], "percent", data[3] <= 100 ? DP_HEALTH_AVAILABLE : DP_HEALTH_INVALID);
    scalar(device, "available_spare_threshold", data[4], "percent", data[4] <= 100 ? DP_HEALTH_AVAILABLE : DP_HEALTH_INVALID);
    scalar(device, "percentage_used", data[5], "manufacturer endurance percent used (255 is saturated)", DP_HEALTH_AVAILABLE);
    dp_health_field *endurance = field(device, "estimated_remaining_endurance", "manufacturer estimate percent; not failure probability", DP_HEALTH_AVAILABLE);
    if (endurance != NULL) {
        (void)snprintf(endurance->raw, sizeof(endurance->raw), "%u", (unsigned int)data[5]);
        (void)snprintf(endurance->value, sizeof(endurance->value), "%u", data[5] < 100 ? 100U - data[5] : 0U);
    }
    for (size_t index = 0; index < 10; ++index) {
        dp_health_field *result;
        dp_u128_decode(data + 32 + index * 16, &numbers[index]);
        dp_health_state state = index < 2 && dp_u128_zero(&numbers[index]) ? DP_HEALTH_NOT_REPORTED : DP_HEALTH_AVAILABLE;
        result = field(device, counters[index], index < 2 ? "1000 x 512-byte units, rounded up" :
            (index == 4 ? "minutes" : (index == 6 ? "hours" : "count")), state);
        if (result != NULL) {
            (void)dp_u128_format(&numbers[index], 1, result->raw, sizeof(result->raw));
            if (state == DP_HEALTH_AVAILABLE) { memmove(result->value, result->raw, sizeof(result->value)); }
        }
        if (index < 2) {
            result = field(device, index == 0 ? "data_read_bytes_upper_quantized" : "data_written_bytes_upper_quantized", "bytes; raw data units x 512000", state);
            if (result != NULL) {
                (void)dp_u128_format(&numbers[index], 1, result->raw, sizeof(result->raw));
                if (state == DP_HEALTH_AVAILABLE) { (void)dp_u128_format(&numbers[index], 512000, result->value, sizeof(result->value)); }
            }
        }
    }
    for (size_t index = 0; index < 2; ++index) {
        uint32_t minutes = le32(data + 192 + index * 4);
        bool thresholds = device->identity.valid && device->identity.critical_temperature != 0 &&
            device->identity.critical_temperature != UINT16_MAX &&
            (index == 1 || (device->identity.warning_temperature != 0 && device->identity.warning_temperature != UINT16_MAX));
        dp_health_state state = minutes != 0 || thresholds ? DP_HEALTH_AVAILABLE :
            (device->identity.valid ? DP_HEALTH_NOT_REPORTED : DP_HEALTH_UNKNOWN);
        scalar(device, index == 0 ? "warning_composite_temperature_time" : "critical_composite_temperature_time", minutes, "minutes", state);
    }
    for (size_t index = 0; index < 8; ++index) {
        char name[64]; (void)snprintf(name, sizeof(name), "temperature_sensor_%zu", index + 1);
        temperature(device, name, le16(data + 200 + index * 2));
    }
    for (size_t index = 0; index < 4; ++index) {
        static const char *names[] = {"thermal_transition_count_1", "thermal_transition_count_2", "thermal_time_1", "thermal_time_2"};
        uint32_t raw = le32(data + 216 + index * 4);
        dp_health_state state = !device->identity.valid ? DP_HEALTH_UNKNOWN :
            (device->identity.version < 0x00010300 ? DP_HEALTH_UNSUPPORTED :
            (raw != 0 ? DP_HEALTH_AVAILABLE : DP_HEALTH_UNKNOWN));
        scalar(device, names[index], raw, index < 2 ? "count; zero may mean unimplemented" : "seconds; zero may mean unimplemented", state);
    }
    if (!valid) {
        for (size_t index = 0; index < device->field_count; ++index) {
            device->fields[index].raw[0] = device->fields[index].value[0] = '\0';
            device->fields[index].state = device->smart_query.state == DP_HEALTH_AVAILABLE ? DP_HEALTH_INVALID : device->smart_query.state;
        }
        device->assessment = DP_HEALTH_INSUFFICIENT; reason(device, "No valid SMART payload; condition is unknown");
        return false;
    }
    device->assessment = DP_HEALTH_NO_WARNINGS;
    if (warning != 0) {
        device->assessment = (warning & known_mask & 0x3c) != 0 ? DP_HEALTH_CRITICAL : DP_HEALTH_WARNING;
        for (size_t index = 0; index < 8; ++index) {
            if ((warning & known_mask & (1U << index)) != 0) { reason(device, warnings[index]); }
        }
        if ((warning & (uint8_t)~known_mask) != 0) { reason(device, "Unrecognized/reserved warning bits require interpretation"); }
    }
    if (data[3] > 100 || data[4] > 100) {
        if (device->assessment == DP_HEALTH_NO_WARNINGS) { device->assessment = DP_HEALTH_INSUFFICIENT; }
        reason(device, "Invalid spare percentage fields");
    } else if (data[3] < data[4]) {
        if (device->assessment != DP_HEALTH_CRITICAL) { device->assessment = DP_HEALTH_WARNING; }
        reason(device, "Reported spare is below its threshold");
    }
    if ((composite == 0 || composite == UINT16_MAX) && device->assessment == DP_HEALTH_NO_WARNINGS) {
        device->assessment = DP_HEALTH_INSUFFICIENT;
        reason(device, "Composite temperature is unavailable or invalid");
    }
    if (data[5] >= 100) {
        if (device->assessment != DP_HEALTH_CRITICAL) { device->assessment = DP_HEALTH_WARNING; }
        reason(device, "Manufacturer endurance estimate consumed; not a failure prediction");
    }
    if (!dp_u128_zero(&numbers[8])) {
        if (device->assessment != DP_HEALTH_CRITICAL) { device->assessment = DP_HEALTH_WARNING; }
        reason(device, "Historical unrecovered media/data-integrity errors are reported");
    }
    if (!dp_u128_zero(&numbers[9])) { reason(device, "General error-log count is not proof of NAND failure"); }
    if (device->identity.valid && composite != 0 && composite != UINT16_MAX) {
        if (device->identity.critical_temperature != 0 && device->identity.critical_temperature != UINT16_MAX && composite >= device->identity.critical_temperature) {
            device->assessment = DP_HEALTH_CRITICAL; reason(device, "Composite temperature meets the device critical threshold");
        } else if (device->identity.warning_temperature != 0 && device->identity.warning_temperature != UINT16_MAX && composite >= device->identity.warning_temperature) {
            if (device->assessment != DP_HEALTH_CRITICAL) { device->assessment = DP_HEALTH_WARNING; }
            reason(device, "Composite temperature meets the device warning threshold");
        }
    }
    if (device->assessment == DP_HEALTH_NO_WARNINGS) { reason(device, "No reported critical warnings in the returned scope; this does not prove media integrity"); }
    return true;
}

bool dp_health_parse_errors(const unsigned char *data, size_t length, const dp_nvme_identity *identity, dp_health_device *device)
{
    if (device != NULL) { device->error_count = 0; }
    if (data == NULL || identity == NULL || device == NULL || !identity->valid || length == 0 || length % 64 != 0 ||
        length / 64 > DP_HEALTH_ERROR_ENTRIES || length / 64 > identity->error_entries) { return false; }
    device->error_count = length / 64;
    for (size_t index = 0; index < device->error_count; ++index) {
        const unsigned char *entry = data + index * 64;
        dp_nvme_error *result = &device->errors[index]; memset(result, 0, sizeof(*result));
        result->count = le64(entry); result->valid = result->count != 0;
        if (!result->valid) { continue; }
        result->status = le16(entry + 12);
        result->submission_queue_id = le16(entry + 8); result->command_id = le16(entry + 10);
        result->parameter_error_location_raw = le16(entry + 14);
        result->status_code = (uint8_t)((result->status >> 1) & 255U);
        result->status_type = (uint8_t)((result->status >> 9) & 7U);
        result->namespace_id = le32(entry + 24); result->raw_lba = le64(entry + 16);
        result->namespace_valid = result->namespace_id != 0 && result->namespace_id != UINT32_MAX;
        result->lba_applicable = result->namespace_valid && result->raw_lba != UINT64_MAX && le16(entry + 8) != UINT16_MAX &&
            (result->status_type == 2 || (result->status_type == 0 && result->status_code == 0x80));
    }
    return true;
}

const char *dp_health_state_name(dp_health_state state)
{
    switch (state) {
    case DP_HEALTH_AVAILABLE: return "available";
    case DP_HEALTH_UNSUPPORTED: return "unsupported";
    case DP_HEALTH_INVALID: return "invalid";
    case DP_HEALTH_NOT_REPORTED: return "not_reported";
    case DP_HEALTH_UNKNOWN: return "unknown_or_not_implemented";
    default: return "unavailable";
    }
}
const char *dp_health_assessment_name(dp_health_assessment assessment)
{
    switch (assessment) {
    case DP_HEALTH_NO_WARNINGS: return "no_reported_critical_warnings";
    case DP_HEALTH_WARNING: return "device_reported_warning";
    case DP_HEALTH_CRITICAL: return "device_reported_critical_condition";
    default: return "unknown_or_insufficient_data";
    }
}

const char *dp_nvme_status_description(uint8_t type, uint8_t code)
{
    if (type == 0) {
        switch (code) {
        case 0x00: return "Successful Completion";
        case 0x01: return "Invalid Command Opcode";
        case 0x02: return "Invalid Field in Command";
        case 0x03: return "Command ID Conflict";
        case 0x04: return "Data Transfer Error";
        case 0x05: return "Commands Aborted due to Power Loss Notification";
        case 0x06: return "Internal Error";
        case 0x07: return "Command Abort Requested";
        case 0x80: return "LBA Out of Range";
        case 0x81: return "Capacity Exceeded";
        case 0x82: return "Namespace Not Ready";
        default: return "Unrecognized Generic Command Status (see raw code)";
        }
    }
    if (type == 2) {
        switch (code) {
        case 0x80: return "Write Fault";
        case 0x81: return "Unrecovered Read Error";
        case 0x82: return "End-to-end Guard Check Error";
        case 0x83: return "End-to-end Application Tag Check Error";
        case 0x84: return "End-to-end Reference Tag Check Error";
        case 0x85: return "Compare Failure";
        case 0x86: return "Access Denied";
        default: return "Unrecognized Media/Data Integrity Status (see raw code)";
        }
    }
    if (type == 1) { return "Command-specific Status (see raw code)"; }
    if (type == 3) { return "Path-related Status (see raw code)"; }
    if (type == 7) { return "Vendor-specific Status (not interpreted)"; }
    return "Reserved/unrecognized Status Code Type";
}
