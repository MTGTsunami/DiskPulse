#include "health.h"
#include "nvme_compat.h"
#include "utils.h"
#include <stdlib.h>
#include <string.h>

/* There is deliberately no pass-through or generic command API in this module.
 * Allowlist: property metadata, device number, Identify Controller, SMART 02h,
 * Error Information 01h. Raw handles always request access 0 / OPEN_EXISTING. */
static dp_health_state query_state(DWORD error)
{
    return error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_FUNCTION ? DP_HEALTH_UNSUPPORTED : DP_HEALTH_UNAVAILABLE;
}

static bool protocol_query(HANDLE handle, dp_health_operation operation, uint32_t property,
                            unsigned char *payload, size_t capacity, dp_health_query *result)
{
    unsigned char buffer[4144];
    const unsigned char *data = NULL;
    size_t size = 0, returned_data = 0;
    DWORD returned = 0;
    result->property = property;
    if (!dp_health_build_query(operation, property, buffer, sizeof(buffer), &size)) {
        result->state = DP_HEALTH_INVALID; result->windows_error = ERROR_INVALID_PARAMETER; return false;
    }
    result->attempted = true;
    if (!DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY, buffer, (DWORD)size,
                         buffer, (DWORD)size, &returned, NULL)) {
        result->windows_error = GetLastError(); result->state = query_state(result->windows_error);
    } else if (!dp_health_protocol_payload(buffer, size, returned, operation, &data, &returned_data) || returned_data > capacity) {
        result->state = DP_HEALTH_INVALID; result->windows_error = ERROR_INVALID_DATA;
    } else {
        memcpy(payload, data, returned_data);
        result->state = DP_HEALTH_AVAILABLE; result->windows_error = 0;
    }
    SecureZeroMemory(buffer, sizeof(buffer)); /* Identify also contains an unused serial number. */
    return result->state == DP_HEALTH_AVAILABLE;
}

bool dp_health_temperature_query(const dp_physical_disk *expected, dp_health_temperature *result)
{
    wchar_t path[64]; HANDLE handle;
    STORAGE_DEVICE_NUMBER number;
    STORAGE_PROPERTY_QUERY query = {0};
    unsigned char smart[512] = {0}, *metadata = NULL;
    dp_physical_disk observed = {0}; dp_health_query smart_query = {0};
    DWORD returned;
    if (result == NULL) { return false; }
    memset(result,0,sizeof(*result)); result->state=DP_HEALTH_UNAVAILABLE;
    result->property=StorageAdapterProtocolSpecificProperty;
    if (expected == NULL || !expected->metadata_available || expected->number > 65535 || strcmp(expected->bus,"NVMe") != 0) {
        result->windows_error=ERROR_NOT_SUPPORTED; result->state=DP_HEALTH_UNSUPPORTED; return false;
    }
    (void)swprintf(path,64,L"\\\\.\\PhysicalDrive%lu",(unsigned long)expected->number);
    handle=CreateFileW(path,0,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if (handle==INVALID_HANDLE_VALUE) { result->windows_error=GetLastError(); return false; }
    if (!DeviceIoControl(handle,IOCTL_STORAGE_GET_DEVICE_NUMBER,NULL,0,&number,sizeof(number),&returned,NULL)) {
        result->windows_error=GetLastError(); goto cleanup_temperature;
    }
    if (returned!=sizeof(number) || number.DeviceType!=FILE_DEVICE_DISK || number.DeviceNumber!=expected->number) {
        result->windows_error=ERROR_NOT_SAME_DEVICE; goto cleanup_temperature;
    }
    metadata=calloc(65536,1);
    if (metadata==NULL) { result->windows_error=ERROR_NOT_ENOUGH_MEMORY; goto cleanup_temperature; }
    query.PropertyId=StorageDeviceProperty; query.QueryType=PropertyStandardQuery;
    if (!DeviceIoControl(handle,IOCTL_STORAGE_QUERY_PROPERTY,&query,sizeof(query),metadata,65536,&returned,NULL)) {
        result->windows_error=GetLastError(); goto cleanup_temperature;
    }
    if (returned>65536 || !dp_device_descriptor_parse(metadata,returned,&observed)) {
        result->windows_error=ERROR_INVALID_DATA; goto cleanup_temperature;
    }
    STORAGE_DEVICE_DESCRIPTOR descriptor;
    memcpy(&descriptor,metadata,sizeof(descriptor));
    if (descriptor.Version!=sizeof(descriptor) || descriptor.DeviceType!=0 || strcmp(observed.bus,"NVMe")!=0 ||
        strcmp(observed.model,expected->model)!=0 || strcmp(observed.firmware,expected->firmware)!=0) {
        result->windows_error=ERROR_NOT_SAME_DEVICE; goto cleanup_temperature;
    }
    /* Poll only SMART at controller scope. No Identify/Error log, namespace retry,
     * RAE downgrade, or configuration command is issued by this entry point. */
    result->identity_verified=true;
    if (!protocol_query(handle,DP_HEALTH_SMART,StorageAdapterProtocolSpecificProperty,smart,sizeof(smart),&smart_query)) {
        result->state=smart_query.state; result->windows_error=smart_query.windows_error; goto cleanup_temperature;
    }
    if (!DeviceIoControl(handle,IOCTL_STORAGE_GET_DEVICE_NUMBER,NULL,0,&number,sizeof(number),&returned,NULL)) {
        result->identity_verified=false; result->windows_error=GetLastError(); goto cleanup_temperature;
    }
    if (returned!=sizeof(number) || number.DeviceType!=FILE_DEVICE_DISK || number.DeviceNumber!=expected->number) {
        result->identity_verified=false; result->windows_error=ERROR_NOT_SAME_DEVICE; goto cleanup_temperature;
    }
    result->kelvin=(uint16_t)((uint16_t)smart[1] | ((uint16_t)smart[2]<<8));
    result->value_reported=true;
    result->state=result->kelvin==0 ? DP_HEALTH_NOT_REPORTED : (result->kelvin==UINT16_MAX ? DP_HEALTH_INVALID : DP_HEALTH_AVAILABLE);
    if (result->state!=DP_HEALTH_AVAILABLE) { result->windows_error=ERROR_INVALID_DATA; }
cleanup_temperature:
    SecureZeroMemory(smart,sizeof(smart));
    if (metadata!=NULL) { SecureZeroMemory(metadata,65536); free(metadata); }
    if (!CloseHandle(handle)) {
        result->cleanup_error=GetLastError(); result->state=DP_HEALTH_UNAVAILABLE;
        if (result->windows_error==0) { result->windows_error=result->cleanup_error; }
    }
    return result->state==DP_HEALTH_AVAILABLE && result->identity_verified && result->windows_error==0;
}

static void query_device(dp_health_device *device)
{
    wchar_t path[64];
    HANDLE handle;
    STORAGE_DEVICE_NUMBER number = {0};
    STORAGE_PROPERTY_QUERY metadata_query = {0};
    unsigned char *metadata = NULL;
    unsigned char identify[4096] = {0}, smart[512] = {0}, errors[512] = {0};
    DWORD returned = 0;
    uint32_t requested = device->metadata.number;
    device->identity_query.state = device->smart_query.state = device->error_query.state = DP_HEALTH_UNAVAILABLE;
    device->access_state = DP_HEALTH_UNAVAILABLE;
    device->assessment = DP_HEALTH_INSUFFICIENT;
    device->scope = "unavailable";
    (void)swprintf(path, 64, L"\\\\.\\PhysicalDrive%lu", (unsigned long)requested);
    handle = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (handle == INVALID_HANDLE_VALUE) {
        device->access_error = GetLastError(); device->smart_query.windows_error = device->access_error;
        (void)dp_health_parse_smart(NULL, 0, device); return;
    }
    if (!DeviceIoControl(handle, IOCTL_STORAGE_GET_DEVICE_NUMBER, NULL, 0, &number, sizeof(number), &returned, NULL)) {
        device->access_error = GetLastError(); goto cleanup;
    }
    /* PartitionNumber is meaningful for partitionable devices, and is -1 only
     * for non-partitionable devices. Do not mistake a whole-disk value 0 for an
     * identity mismatch. The constructed physical path, type and disk number
     * establish which disk is queried. */
    if (returned != sizeof(number) || number.DeviceType != FILE_DEVICE_DISK || number.DeviceNumber != requested) {
        device->access_state = DP_HEALTH_INVALID; device->access_error = ERROR_INVALID_DATA; goto cleanup;
    }
    device->reported_partition_number = number.PartitionNumber;
    device->number_verified = true; device->access_state = DP_HEALTH_AVAILABLE;
    metadata = calloc(65536, 1);
    if (metadata == NULL) { device->metadata.query_error = ERROR_NOT_ENOUGH_MEMORY; goto cleanup; }
    metadata_query.PropertyId = StorageDeviceProperty; metadata_query.QueryType = PropertyStandardQuery;
    if (!DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY, &metadata_query, sizeof(metadata_query), metadata,
                         65536, &returned, NULL)) { device->metadata.query_error = GetLastError(); goto cleanup; }
    if (returned > 65536 || !dp_device_descriptor_parse(metadata, returned, &device->metadata)) {
        device->metadata.query_error = ERROR_INVALID_DATA; goto cleanup;
    }
    if (strcmp(device->metadata.bus, "NVMe") != 0) {
        device->identity_query.state = device->smart_query.state = device->error_query.state = DP_HEALTH_UNSUPPORTED;
        device->smart_query.windows_error = ERROR_NOT_SUPPORTED;
        device->scope = "non-NVMe; ATA/SATA SMART read-only backend deferred";
        goto cleanup;
    }
    if (protocol_query(handle, DP_HEALTH_IDENTIFY, StorageAdapterProtocolSpecificProperty,
                       identify, sizeof(identify), &device->identity_query)) {
        if (!dp_health_parse_identify(identify, sizeof(identify), &device->identity)) {
            device->identity_query.state = DP_HEALTH_INVALID; device->identity_query.windows_error = ERROR_INVALID_DATA;
        }
    }
    if (device->identity.valid) {
        (void)snprintf(device->metadata.model, sizeof(device->metadata.model), "%s", device->identity.model);
        (void)snprintf(device->metadata.firmware, sizeof(device->metadata.firmware), "%s", device->identity.firmware);
    }
    if (!protocol_query(handle, DP_HEALTH_SMART, StorageAdapterProtocolSpecificProperty,
                        smart, sizeof(smart), &device->smart_query) &&
        device->identity.valid && device->identity.namespace_smart &&
        (device->smart_query.windows_error == ERROR_NOT_SUPPORTED || device->smart_query.windows_error == ERROR_INVALID_FUNCTION)) {
        DWORD adapter_error = device->smart_query.windows_error;
        /* Same handle, capability-gated namespace scope only. Never probe an
         * unadvertised namespace SMART interface or retry command/I/O errors.
         * Property queries leave command NSID selection to Windows. */
        (void)protocol_query(handle, DP_HEALTH_SMART, StorageDeviceProtocolSpecificProperty,
                            smart, sizeof(smart), &device->smart_query);
        device->smart_query.adapter_error = adapter_error;
    }
    device->scope = device->smart_query.property == StorageAdapterProtocolSpecificProperty ?
        "controller (Windows adapter protocol query)" : "device/namespace (Windows-selected scope; namespace ID not queried)";
    if (device->smart_query.state == DP_HEALTH_AVAILABLE) {
        if (!dp_health_parse_smart(smart, sizeof(smart), device)) {
            device->smart_query.state = DP_HEALTH_INVALID; device->smart_query.windows_error = ERROR_INVALID_DATA;
        }
    }
    if (device->identity.valid && device->identity.error_entries >= DP_HEALTH_ERROR_ENTRIES) {
        if (protocol_query(handle, DP_HEALTH_ERRORS, StorageAdapterProtocolSpecificProperty,
                           errors, sizeof(errors), &device->error_query) &&
            !dp_health_parse_errors(errors, sizeof(errors), &device->identity, device)) {
            device->error_query.state = DP_HEALTH_INVALID; device->error_query.windows_error = ERROR_INVALID_DATA;
        }
    } else {
        /* Windows adapter log queries require >=512 bytes. Do not over-read a
         * controller advertising fewer than eight entries or unknown ELPE. */
        device->error_query.state = device->identity.valid ? DP_HEALTH_UNSUPPORTED : DP_HEALTH_UNAVAILABLE;
        device->error_query.windows_error = device->identity.valid ? ERROR_NOT_SUPPORTED : ERROR_NOT_READY;
    }
cleanup:
    if (device->smart_query.state != DP_HEALTH_AVAILABLE) {
        if (device->smart_query.windows_error == 0) {
            device->smart_query.windows_error = device->access_error != 0 ? device->access_error : device->metadata.query_error;
        }
        (void)dp_health_parse_smart(NULL, 0, device);
    }
    SecureZeroMemory(identify, sizeof(identify));
    if (metadata != NULL) { SecureZeroMemory(metadata, 65536); free(metadata); }
    if (!CloseHandle(handle)) { device->cleanup_error = GetLastError(); }
}

static bool add_disk(dp_health_report *report, uint32_t number)
{
    for (size_t index = 0; index < report->device_count; ++index) {
        if (report->devices[index].metadata.number == number) { return true; }
    }
    if (report->device_count == DP_MAX_DISKS) { report->truncated = true; return false; }
    report->devices[report->device_count++].metadata.number = number;
    return true;
}

void dp_health_collect(const dp_health_options *options, dp_health_report *report)
{
    memset(report, 0, sizeof(*report)); report->options = *options;
    report->selection_state = DP_HEALTH_AVAILABLE;
    if (options->by_drive) {
        wchar_t root[] = L"C:\\", dos[] = L"C:", mapping[512];
        dp_disk_info volume;
        root[0] = dos[0] = options->drive;
        UINT type = GetDriveTypeW(root);
        if ((type != DRIVE_FIXED && type != DRIVE_REMOVABLE) || !QueryDosDeviceW(dos, mapping, 512) ||
            !dp_native_volume_mapping(mapping)) {
            report->selection_state = DP_HEALTH_UNSUPPORTED; report->selection_error = ERROR_NOT_SUPPORTED;
        } else {
            (void)dp_disk_info_query(options->drive, &volume);
            if (!volume.topology_available) {
                report->selection_state = DP_HEALTH_UNAVAILABLE;
                report->selection_error = volume.topology_error != 0 ? volume.topology_error : ERROR_NOT_READY;
            } else {
                for (size_t index = 0; index < volume.disk_count; ++index) { (void)add_disk(report, volume.disks[index].number); }
                report->truncated = volume.topology_truncated;
            }
        }
    } else if (options->all_disks) {
        wchar_t *names = calloc(32768, sizeof(*names));
        if (names == NULL) { report->selection_state = DP_HEALTH_UNAVAILABLE; report->selection_error = ERROR_NOT_ENOUGH_MEMORY; }
        else {
            DWORD returned = QueryDosDeviceW(NULL, names, 32768);
            if (returned == 0 || returned > 32768) {
                report->selection_state = DP_HEALTH_UNAVAILABLE; report->selection_error = GetLastError();
            } else {
                size_t offset = 0;
                while (offset < returned && names[offset] != L'\0') {
                    size_t length = 0; uint64_t number;
                    while (offset + length < returned && names[offset + length] != L'\0') { ++length; }
                    if (offset + length == returned) { report->selection_state = DP_HEALTH_INVALID; report->selection_error = ERROR_INVALID_DATA; break; }
                    if (length > 13 && wcsncmp(names + offset, L"PhysicalDrive", 13) == 0 &&
                        dp_parse_u64(names + offset + 13, &number) && number <= 65535) { (void)add_disk(report, (uint32_t)number); }
                    offset += length + 1;
                }
            }
            free(names);
        }
    } else { (void)add_disk(report, options->disk); }
    /* Stable numeric order, not the incidental DOS namespace enumeration order. */
    for (size_t index = 1; index < report->device_count; ++index) {
        uint32_t number = report->devices[index].metadata.number; size_t slot = index;
        while (slot != 0 && report->devices[slot - 1].metadata.number > number) {
            report->devices[slot].metadata.number = report->devices[slot - 1].metadata.number; --slot;
        }
        report->devices[slot].metadata.number = number;
    }
    if (report->device_count == 0 && report->selection_state == DP_HEALTH_AVAILABLE) {
        report->selection_state = DP_HEALTH_UNAVAILABLE; report->selection_error = ERROR_NOT_FOUND;
    }
    report->exit_code = report->selection_state != DP_HEALTH_AVAILABLE || report->device_count == 0 ? DP_EXIT_IO : DP_EXIT_OK;
    for (size_t index = 0; index < report->device_count; ++index) {
        query_device(&report->devices[index]);
        if (report->devices[index].cleanup_error != 0) { report->exit_code = DP_EXIT_IO; }
        if (report->devices[index].smart_query.state != DP_HEALTH_AVAILABLE && report->exit_code == DP_EXIT_OK) { report->exit_code = DP_EXIT_INCOMPLETE; }
    }
    if (report->truncated && report->exit_code == DP_EXIT_OK) { report->exit_code = DP_EXIT_INCOMPLETE; }
}
