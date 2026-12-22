#ifndef DISKPULSE_HEALTH_H
#define DISKPULSE_HEALTH_H

#include "benchmark.h"
#include "disk_info.h"
#include <stdio.h>

#define DP_HEALTH_MAX_FIELDS 64
#define DP_HEALTH_ERROR_ENTRIES 8
#define DP_HEALTH_EXPORT_CAPACITY ((size_t)1048576)

typedef enum dp_health_state {
    DP_HEALTH_AVAILABLE, DP_HEALTH_UNAVAILABLE, DP_HEALTH_UNSUPPORTED,
    DP_HEALTH_INVALID, DP_HEALTH_NOT_REPORTED, DP_HEALTH_UNKNOWN
} dp_health_state;
typedef enum dp_health_operation { DP_HEALTH_IDENTIFY, DP_HEALTH_SMART, DP_HEALTH_ERRORS } dp_health_operation;
typedef enum dp_health_assessment { DP_HEALTH_NO_WARNINGS, DP_HEALTH_WARNING, DP_HEALTH_CRITICAL, DP_HEALTH_INSUFFICIENT } dp_health_assessment;
typedef struct dp_u128 { uint32_t words[4]; } dp_u128;
typedef struct dp_health_query {
    bool attempted;
    dp_health_state state;
    uint32_t windows_error;
    uint32_t adapter_error;
    uint32_t property;
} dp_health_query;
typedef struct dp_health_field {
    char name[64];
    char raw[64];
    char value[64];
    const char *unit;
    dp_health_state state;
} dp_health_field;
typedef struct dp_nvme_identity {
    bool valid;
    uint32_t version;
    uint8_t elpe_raw;
    uint16_t error_entries;
    uint16_t warning_temperature;
    uint16_t critical_temperature;
    bool thermal_management;
    bool namespace_smart;
    char model[41];
    char firmware[9];
} dp_nvme_identity;
typedef struct dp_nvme_error {
    bool valid;
    uint64_t count;
    uint16_t status;
    uint16_t submission_queue_id, command_id, parameter_error_location_raw;
    uint8_t status_code, status_type;
    uint32_t namespace_id;
    uint64_t raw_lba;
    bool namespace_valid;
    bool lba_applicable;
} dp_nvme_error;
typedef struct dp_health_device {
    dp_physical_disk metadata;
    dp_health_query identity_query, smart_query, error_query;
    dp_nvme_identity identity;
    dp_health_state access_state;
    uint32_t access_error;
    uint32_t cleanup_error;
    bool number_verified;
    uint32_t reported_partition_number;
    dp_health_assessment assessment;
    char reasons[1024];
    dp_health_field fields[DP_HEALTH_MAX_FIELDS];
    size_t field_count;
    dp_nvme_error errors[DP_HEALTH_ERROR_ENTRIES];
    size_t error_count;
    const char *scope;
} dp_health_device;
typedef struct dp_health_options {
    bool by_drive, all_disks;
    wchar_t drive;
    uint32_t disk;
    dp_output_format output;
} dp_health_options;
typedef struct dp_health_report {
    dp_health_options options;
    dp_health_state selection_state;
    uint32_t selection_error;
    bool truncated;
    dp_health_device devices[DP_MAX_DISKS];
    size_t device_count;
    int exit_code;
} dp_health_report;

typedef struct dp_health_temperature {
    dp_health_state state;
    bool identity_verified, value_reported;
    uint16_t kelvin;
    uint32_t windows_error, cleanup_error, property;
} dp_health_temperature;
/* Access-0, same expected disk/model/firmware, SMART log only. No Identify,
 * Error Information log, scope fallback, or configuration-changing command. */
bool dp_health_temperature_query(const dp_physical_disk *expected, dp_health_temperature *result);
bool dp_health_temperature_valid(const dp_health_temperature *result);

bool dp_health_requested(int argc, const wchar_t *const argv[]);
bool dp_health_parse_cli(int argc, const wchar_t *const argv[], dp_health_options *options, char *error, size_t size);
int dp_health_run(const dp_health_options *options);
void dp_u128_decode(const unsigned char bytes[16], dp_u128 *number);
bool dp_u128_format(const dp_u128 *number, uint32_t factor, char *text, size_t capacity);
bool dp_u128_zero(const dp_u128 *number);
bool dp_health_build_query(dp_health_operation operation, uint32_t property, unsigned char *buffer, size_t capacity, size_t *length);
bool dp_health_protocol_payload(const void *buffer, size_t capacity, size_t returned,
                                dp_health_operation operation, const unsigned char **payload, size_t *length);
bool dp_health_parse_identify(const unsigned char *data, size_t length, dp_nvme_identity *identity);
bool dp_health_parse_smart(const unsigned char *data, size_t length, dp_health_device *device);
bool dp_health_parse_errors(const unsigned char *data, size_t length, const dp_nvme_identity *identity, dp_health_device *device);
void dp_health_collect(const dp_health_options *options, dp_health_report *report);
bool dp_health_serialize(const dp_health_report *report, dp_output_format format, char *buffer, size_t capacity, size_t *length);
bool dp_health_print(const dp_health_report *report, FILE *stream);
const char *dp_health_state_name(dp_health_state state);
const char *dp_health_assessment_name(dp_health_assessment assessment);
const char *dp_nvme_status_description(uint8_t type, uint8_t code);

#endif
