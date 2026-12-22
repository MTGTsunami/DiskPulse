#include "scan.h"
#include "utils.h"
#include <winioctl.h>
#include <stdlib.h>
#include <string.h>

typedef struct native_reader {
    HANDLE handle;
    dp_cancel *cancel;
    uint64_t capacity;
    uint64_t authorized_start, authorized_end; /* Validated half-open byte interval. */
    uint32_t sector, physical;
    bool ready;
    dp_scan_options options;
    dp_scan_target target;
} native_reader;

static bool supported_bus(STORAGE_BUS_TYPE bus)
{
    /* Scan policy is native NVMe only; benchmark/health policies are separate. */
    return bus == BusTypeNvme;
}

static bool native_read(void *opaque, uint64_t offset, void *buffer, uint32_t length, uint32_t *bytes, uint32_t *error)
{
    native_reader *reader = opaque;
    LARGE_INTEGER position;
    DWORD transferred = 0;
    *bytes = 0; *error = 0;
    if (reader == NULL || !reader->ready || reader->handle == INVALID_HANDLE_VALUE || buffer == NULL || length == 0 ||
        offset > reader->capacity || length > reader->capacity - offset || offset > INT64_MAX ||
        offset < reader->authorized_start || offset >= reader->authorized_end || length > reader->authorized_end - offset ||
        offset % reader->sector != 0 || length % reader->sector != 0 || (uintptr_t)buffer % reader->physical != 0) {
        *error = ERROR_INVALID_PARAMETER; return false;
    }
    if (dp_cancelled(reader->cancel)) { *error = ERROR_OPERATION_ABORTED; return false; }
    position.QuadPart = (LONGLONG)offset;
    if (!SetFilePointerEx(reader->handle, position, NULL, FILE_BEGIN)) { *error = GetLastError(); return false; }
    BOOL ok = ReadFile(reader->handle, buffer, length, &transferred, NULL);
    *error = ok ? 0 : GetLastError(); *bytes = transferred;
    return ok != FALSE;
}
static bool native_clock(void *opaque, uint64_t *ticks)
{
    LARGE_INTEGER now; (void)opaque;
    if (!QueryPerformanceCounter(&now) || now.QuadPart < 0) { return false; }
    *ticks = (uint64_t)now.QuadPart; return true;
}
static bool native_cancelled(void *opaque) { return dp_cancelled(((native_reader *)opaque)->cancel); }
static bool native_temperature(void *opaque, dp_health_temperature *result)
{
    native_reader *reader = opaque;
    dp_scan_backend backend = {0}; backend.context = reader;
    memset(result, 0, sizeof(*result)); result->state = DP_HEALTH_UNAVAILABLE;
    if (reader == NULL || !reader->ready) { result->windows_error = ERROR_NOT_READY; return false; }
    if (dp_cancelled(reader->cancel)) { result->windows_error = ERROR_OPERATION_ABORTED; return false; }
    if (!dp_scan_device_verify(&reader->options, &reader->target, &backend)) { result->windows_error = ERROR_MEDIA_CHANGED; return false; }
    bool ok = dp_health_temperature_query(&reader->target.metadata, result);
    if (!dp_scan_device_verify(&reader->options, &reader->target, &backend)) {
        result->identity_verified = false; result->state = DP_HEALTH_UNAVAILABLE; result->windows_error = ERROR_MEDIA_CHANGED; return false;
    }
    return ok;
}
static void native_sleep(void *opaque, uint32_t milliseconds) { (void)opaque; Sleep(milliseconds); }
static void native_utc(void *opaque, char *text, size_t size)
{
    SYSTEMTIME time; (void)opaque; GetSystemTime(&time);
    (void)snprintf(text, size, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ", (unsigned int)time.wYear,
        (unsigned int)time.wMonth, (unsigned int)time.wDay, (unsigned int)time.wHour,
        (unsigned int)time.wMinute, (unsigned int)time.wSecond, (unsigned int)time.wMilliseconds);
}

static bool query_number(HANDLE handle, STORAGE_DEVICE_NUMBER *number, uint32_t *error)
{
    DWORD returned;
    if (!DeviceIoControl(handle, IOCTL_STORAGE_GET_DEVICE_NUMBER, NULL, 0, number, sizeof(*number), &returned, NULL)) {
        *error = GetLastError(); return false;
    }
    if (returned != sizeof(*number) || number->DeviceType != FILE_DEVICE_DISK) { *error = ERROR_NOT_SUPPORTED; return false; }
    return true;
}
static bool query_length(HANDLE handle, uint64_t *capacity, uint32_t *error)
{
    GET_LENGTH_INFORMATION length;
    DWORD returned;
    if (!DeviceIoControl(handle, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &length, sizeof(length), &returned, NULL)) {
        *error = GetLastError(); return false;
    }
    if (returned != sizeof(length) || length.Length.QuadPart <= 0) { *error = ERROR_INVALID_DATA; return false; }
    *capacity = (uint64_t)length.Length.QuadPart; return true;
}

static bool query_extent(HANDLE handle, const dp_scan_target *target, uint64_t *physical_start, uint32_t *error)
{
    VOLUME_DISK_EXTENTS extents;
    DWORD returned;
    if (!DeviceIoControl(handle, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, &extents, sizeof(extents), &returned, NULL)) {
        DWORD code = GetLastError(); *error = code == ERROR_MORE_DATA ? ERROR_NOT_SUPPORTED : code; return false;
    }
    if (returned < offsetof(VOLUME_DISK_EXTENTS, Extents) + sizeof(DISK_EXTENT) || returned > sizeof(extents) ||
        extents.NumberOfDiskExtents != 1 || extents.Extents[0].DiskNumber != target->disk ||
        extents.Extents[0].StartingOffset.QuadPart < 0 || extents.Extents[0].ExtentLength.QuadPart <= 0 ||
        (uint64_t)extents.Extents[0].ExtentLength.QuadPart != target->capacity ||
        (uint64_t)extents.Extents[0].StartingOffset.QuadPart > (uint64_t)INT64_MAX - target->capacity) {
        *error = ERROR_NOT_SUPPORTED; return false;
    }
    *physical_start = (uint64_t)extents.Extents[0].StartingOffset.QuadPart;
    return true;
}

bool dp_scan_device_open(const dp_scan_options *options, dp_cancel *cancel, dp_scan_target *target,
                         dp_scan_backend *backend, uint32_t *error, char *message, size_t size)
{
    native_reader *reader = NULL;
    STORAGE_DEVICE_NUMBER number;
    STORAGE_ACCESS_ALIGNMENT_DESCRIPTOR alignment;
    STORAGE_PROPERTY_QUERY query = {0};
    LARGE_INTEGER frequency;
    DWORD returned;
    uint64_t length;
    const char *stage = "Invalid scan target or missing confirmation";
    memset(target, 0, sizeof(*target)); memset(backend, 0, sizeof(*backend)); *error = ERROR_INVALID_PARAMETER;
    backend->cleanup.state = DP_SCAN_CLEANUP_NONE_OPENED;
    target->volume_scope = options->by_drive;
    if (!options->confirmed || (!options->by_drive && options->disk > 65535)) { goto failed; }
    if (dp_cancelled(cancel)) { *error = ERROR_OPERATION_ABORTED; stage = "Scan cancelled before raw-device open"; goto failed; }
    if (options->by_drive) {
        wchar_t root[] = L"F:\\", dos[] = L"F:", mapping[512];
        if (options->drive < L'A' || options->drive > L'Z') { goto failed; }
        root[0] = dos[0] = options->drive;
        UINT type = GetDriveTypeW(root);
        stage = "Only local native volumes with one physical extent are supported";
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) { *error = ERROR_NOT_SUPPORTED; goto failed; }
        if (!QueryDosDeviceW(dos, mapping, 512)) { *error = GetLastError(); goto failed; }
        if (!dp_native_volume_mapping(mapping)) { *error = ERROR_NOT_SUPPORTED; goto failed; }
        if (!GetVolumeNameForVolumeMountPointW(root, target->volume, 64)) { *error = GetLastError(); goto failed; }
        if (wcslen(target->volume) != 49 || wcsncmp(target->volume, L"\\\\?\\Volume{", 11) != 0 || target->volume[48] != L'\\') { *error = ERROR_INVALID_DATA; goto failed; }
        (void)swprintf(target->path, 128, L"%ls", target->volume); target->path[48] = L'\0';
    } else { (void)swprintf(target->path, 128, L"\\\\.\\PhysicalDrive%lu", (unsigned long)options->disk); }
    reader = calloc(1, sizeof(*reader));
    if (reader == NULL) { *error = ERROR_NOT_ENOUGH_MEMORY; goto failed; }
    reader->handle = INVALID_HANDLE_VALUE;
    backend->context = reader;
    reader->cancel = cancel;
    /* This is the only raw scan open. Never add write rights, CREATE_NEW,
     * lock/dismount FSCTLs, or a physical-device fallback for a volume target. */
    target->open_attempted = true;
    reader->handle = CreateFileW(target->path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL, OPEN_EXISTING, FILE_FLAG_NO_BUFFERING, NULL);
    stage = "Cannot open raw target for GENERIC_READ; no elevation attempted";
    if (reader->handle == INVALID_HANDLE_VALUE) { *error = GetLastError(); goto failed; }
    backend->cleanup.opened = 1; backend->cleanup.state = DP_SCAN_CLEANUP_UNKNOWN;
    stage = "Cannot verify raw target identity and capacity";
    if (!query_number(reader->handle, &number, error)) { target->identity_state = DP_SCAN_ID_QUERY_FAILED; goto failed; }
    target->disk = number.DeviceNumber; target->partition = number.PartitionNumber;
    target->disk_resolved = true; target->identity_state = DP_SCAN_ID_RESOLVED;
    if (!options->by_drive && number.DeviceNumber != options->disk) {
        target->identity_state = DP_SCAN_ID_MISMATCH; *error = ERROR_NOT_SAME_DEVICE; goto failed;
    }
    if (!query_length(reader->handle, &target->capacity, error)) { target->identity_state = DP_SCAN_ID_QUERY_FAILED; goto failed; }
    if (options->by_drive && !query_extent(reader->handle, target, &target->physical_start, error)) {
        stage = "Unsupported or ambiguous volume extent topology"; goto failed;
    }
    query.PropertyId = StorageAccessAlignmentProperty; query.QueryType = PropertyStandardQuery;
    stage = "Unbuffered storage geometry is unavailable or invalid; no buffered fallback";
    if (!DeviceIoControl(reader->handle, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &alignment, sizeof(alignment), &returned, NULL)) {
        *error = GetLastError(); goto failed;
    }
    if (returned != sizeof(alignment) || alignment.Version != sizeof(alignment) || alignment.Size != sizeof(alignment)) {
        *error = ERROR_NOT_SUPPORTED; goto failed;
    }
    target->logical_sector = alignment.BytesPerLogicalSector;
    target->physical_sector = alignment.BytesPerPhysicalSector; target->sector_offset = alignment.BytesOffsetForSectorAlignment;
    target->verified = true;
    if (!dp_scan_geometry_valid(target) || (options->by_drive && target->physical_start % target->logical_sector != 0)) {
        *error = ERROR_NOT_SUPPORTED; goto failed;
    }
    stage = "Scan range/block alignment is invalid or exceeds verified capacity";
    if (!dp_scan_range(options, target, &length)) { *error = ERROR_INVALID_PARAMETER; goto failed; }
    reader->authorized_start = options->offset;
    /* dp_scan_range proves length <= capacity-offset; addition cannot wrap. */
    reader->authorized_end = options->offset + length;
    reader->capacity = target->capacity; reader->sector = target->logical_sector; reader->physical = target->physical_sector;
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0) { *error = ERROR_NOT_SUPPORTED; stage = "QPC unavailable"; goto failed; }
    backend->context = reader; backend->frequency = (uint64_t)frequency.QuadPart;
    backend->read = native_read; backend->clock = native_clock; backend->cancelled = native_cancelled;
    backend->sleep = native_sleep; backend->utc = native_utc;
    backend->temperature = native_temperature;
    stage = "Target identity changed before scanning";
    if (!dp_scan_device_verify(options, target, backend)) { *error = ERROR_MEDIA_CHANGED; goto failed; }
    /* Bus topology is required; display strings may be absent. Never substitute
     * these strings for the handle-based identity checks above. */
    unsigned char *metadata = calloc(65536, 1);
    bool topology_supported = false;
    target->metadata.number = target->disk;
    if (metadata != NULL) {
        query.PropertyId = StorageDeviceProperty;
        if (DeviceIoControl(reader->handle, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), metadata, 65536, &returned, NULL)) {
            if (returned > 65536 || !dp_device_descriptor_parse(metadata, returned, &target->metadata)) { target->metadata.query_error = ERROR_INVALID_DATA; }
            else {
                STORAGE_DEVICE_DESCRIPTOR descriptor;
                memcpy(&descriptor, metadata, sizeof(descriptor));
                topology_supported = descriptor.Version == sizeof(descriptor) && descriptor.DeviceType == 0 && supported_bus(descriptor.BusType);
                if (!topology_supported) { target->metadata.query_error = ERROR_NOT_SUPPORTED; }
            }
        } else { target->metadata.query_error = GetLastError(); }
        SecureZeroMemory(metadata, 65536); free(metadata);
    } else { target->metadata.query_error = ERROR_NOT_ENOUGH_MEMORY; }
    if (!topology_supported) {
        *error = target->metadata.query_error;
        stage = "Scan requires a verified native NVMe direct-access device; every other bus is unsupported";
        goto failed;
    }
    reader->options = *options; reader->target = *target;
    reader->ready = true; /* No raw read callback can pass until every gate succeeds. */
    *error = 0; if (size != 0) { message[0] = '\0'; } return true;
failed:
    if (message != NULL && size != 0) { (void)snprintf(message, size, "%s (Windows error %u).", stage, *error); }
    (void)dp_scan_device_close(backend); /* Records close failures independently of the setup error. */
    dp_scan_cleanup cleanup = backend->cleanup;
    memset(backend, 0, sizeof(*backend)); backend->cleanup = cleanup; target->verified = false;
    return false;
}

bool dp_scan_device_verify(const dp_scan_options *options, dp_scan_target *target, const dp_scan_backend *backend)
{
    native_reader *reader = backend->context;
    STORAGE_DEVICE_NUMBER number;
    uint64_t capacity, start;
    uint32_t error;
    target->number_verified = false;
    if (reader == NULL || !target->disk_resolved || !query_number(reader->handle, &number, &error) ||
        !query_length(reader->handle, &capacity, &error)) { target->identity_state = DP_SCAN_ID_QUERY_FAILED; goto failed; }
    if (number.DeviceNumber != target->disk || (!options->by_drive && number.DeviceNumber != options->disk) ||
        number.PartitionNumber != target->partition || capacity != target->capacity) { target->identity_state = DP_SCAN_ID_MISMATCH; goto failed; }
    if (options->by_drive) {
        wchar_t root[] = L"F:\\", volume[64]; root[0] = options->drive;
        if (!GetVolumeNameForVolumeMountPointW(root, volume, 64) || !query_extent(reader->handle, target, &start, &error)) {
            target->identity_state = DP_SCAN_ID_QUERY_FAILED; goto failed;
        }
        if (CompareStringOrdinal(volume, -1, target->volume, -1, TRUE) != CSTR_EQUAL || start != target->physical_start) {
            target->identity_state = DP_SCAN_ID_MISMATCH; goto failed;
        }
    }
    target->number_verified = true; target->identity_state = DP_SCAN_ID_VERIFIED;
    return true;
failed:
    if (reader != NULL) { reader->ready = false; }
    return false;
}

bool dp_scan_device_close(dp_scan_backend *backend)
{
    native_reader *reader = backend->context;
    bool result = backend->cleanup.state != DP_SCAN_CLEANUP_FAILED;
    DWORD code = 0;
    if (reader != NULL) {
        if (reader->handle != INVALID_HANDLE_VALUE) {
            result = CloseHandle(reader->handle) != FALSE;
            if (!result) { code = GetLastError(); backend->cleanup.state = DP_SCAN_CLEANUP_FAILED; backend->cleanup.windows_error = code; }
            else { ++backend->cleanup.closed; backend->cleanup.state = DP_SCAN_CLEANUP_CLOSED; }
        }
        free(reader); backend->context = NULL;
    }
    if (!result) { SetLastError(backend->cleanup.windows_error); }
    return result;
}
