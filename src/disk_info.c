#include "disk_info.h"

#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <winioctl.h>

bool dp_disk_info_query(wchar_t drive, dp_disk_info *info)
{
    wchar_t root[] = L"C:\\";
    wchar_t volume[64];
    if (info == NULL) {
        return false;
    }
    memset(info, 0, sizeof(*info));
    if (drive < L'A' || drive > L'Z') { return false; }
    root[0] = drive;
    if (!GetVolumeNameForVolumeMountPointW(root, volume, 64)) { return false; }
    return dp_disk_info_query_volume(drive, volume, info);
}

const char *dp_bus_name(unsigned int type)
{
    static const char *names[] = {"Unknown", "SCSI", "ATAPI", "ATA", "IEEE1394", "SSA",
        "Fibre", "USB", "RAID", "iSCSI", "SAS", "SATA", "SD", "MMC", "Virtual",
        "FileBackedVirtual", "StorageSpaces", "NVMe", "SCM", "UFS"};
    return type < sizeof(names) / sizeof(names[0]) ? names[type] : "Unknown";
}

static bool descriptor_string(const unsigned char *data, size_t size, DWORD offset,
                               char *output, size_t capacity)
{
    size_t length = 0;
    output[0] = '\0';
    if (offset == 0) { return true; }
    if (offset < offsetof(STORAGE_DEVICE_DESCRIPTOR, RawDeviceProperties) || offset >= size) { return false; }
    while ((size_t)offset + length < size && data[(size_t)offset + length] != 0) { ++length; }
    if ((size_t)offset + length == size) { return false; }
    while (length != 0 && data[(size_t)offset + length - 1] == ' ') { --length; }
    if (length >= capacity) { length = capacity - 1; }
    for (size_t index = 0; index < length; ++index) {
        unsigned char ch = data[(size_t)offset + index];
        output[index] = ch >= 32 && ch <= 126 ? (char)ch : '?';
    }
    output[length] = '\0';
    return true;
}

bool dp_device_descriptor_parse(const void *data, size_t size, dp_physical_disk *disk)
{
    STORAGE_DEVICE_DESCRIPTOR descriptor;
    char vendor[96], product[128], firmware[64];
    if (data == NULL || disk == NULL || size < sizeof(descriptor)) { return false; }
    memcpy(&descriptor, data, sizeof(descriptor));
    if (descriptor.Size < sizeof(descriptor) || descriptor.Size > size) { return false; }
    size = descriptor.Size;
    if (!descriptor_string(data, size, descriptor.VendorIdOffset, vendor, sizeof(vendor)) ||
        !descriptor_string(data, size, descriptor.ProductIdOffset, product, sizeof(product)) ||
        !descriptor_string(data, size, descriptor.ProductRevisionOffset, firmware, sizeof(firmware))) { return false; }
    (void)snprintf(disk->model, sizeof(disk->model), "%s%s%s", vendor,
        vendor[0] != '\0' && product[0] != '\0' ? " " : "", product);
    (void)snprintf(disk->firmware, sizeof(disk->firmware), "%s", firmware);
    (void)snprintf(disk->bus, sizeof(disk->bus), "%s", dp_bus_name((unsigned int)descriptor.BusType));
    disk->metadata_available = true;
    disk->query_error = 0;
    /* SerialNumberOffset is intentionally ignored: it is unnecessary here. */
    return true;
}

bool dp_volume_extents_parse(const void *data, size_t size, dp_disk_info *info)
{
    DWORD count;
    size_t header = offsetof(VOLUME_DISK_EXTENTS, Extents);
    if (data == NULL || info == NULL || size < header) { return false; }
    memcpy(&count, data, sizeof(count));
    if (count == 0 || (size_t)count > (size - header) / sizeof(DISK_EXTENT)) { return false; }
    info->disk_count = 0;
    info->topology_truncated = false;
    for (DWORD index = 0; index < count; ++index) {
        DISK_EXTENT extent;
        size_t found;
        memcpy(&extent, (const unsigned char *)data + header + (size_t)index * sizeof(extent), sizeof(extent));
        for (found = 0; found < info->disk_count; ++found) {
            if (info->disks[found].number == extent.DiskNumber) { break; }
        }
        if (found != info->disk_count) { continue; }
        if (info->disk_count == DP_MAX_DISKS) { info->topology_truncated = true; continue; }
        memset(&info->disks[info->disk_count], 0, sizeof(info->disks[0]));
        info->disks[info->disk_count++].number = extent.DiskNumber;
    }
    info->topology_available = true;
    return true;
}

static void query_physical(dp_physical_disk *disk)
{
    wchar_t path[64];
    HANDLE device;
    STORAGE_PROPERTY_QUERY query = {0};
    unsigned char *buffer;
    DWORD returned = 0;
    (void)swprintf(path, 64, L"\\\\.\\PhysicalDrive%lu", (unsigned long)disk->number);
    /* Metadata access only. No GENERIC_WRITE, GENERIC_READ, or elevation. */
    device = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (device == INVALID_HANDLE_VALUE) { disk->query_error = GetLastError(); return; }
    buffer = calloc(65536, 1);
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;
    if (buffer == NULL) { disk->query_error = ERROR_NOT_ENOUGH_MEMORY; }
    else if (!DeviceIoControl(device, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                              buffer, 65536, &returned, NULL)) { disk->query_error = GetLastError(); }
    else if (returned > 65536 || !dp_device_descriptor_parse(buffer, returned, disk)) { disk->query_error = ERROR_INVALID_DATA; }
    free(buffer);
    if (!CloseHandle(device)) {
        disk->metadata_available = false;
        disk->query_error = GetLastError(); /* A successful query cannot mask a close failure. */
    }
}

bool dp_disk_info_query_volume(wchar_t drive, const wchar_t *volume, dp_disk_info *info)
{
    ULARGE_INTEGER available, total, free_bytes;
    DWORD sectors, bytes, free_clusters, clusters, returned = 0;
    wchar_t device_path[64];
    HANDLE device;
    unsigned char *buffer;
    if (info == NULL) { return false; }
    memset(info, 0, sizeof(*info));
    if (drive < L'A' || drive > L'Z' || volume == NULL || wcslen(volume) != 49 ||
        wcsncmp(volume, L"\\\\?\\Volume{", 11) != 0 || volume[48] != L'\\') { return false; }
    info->drive = drive;
    (void)swprintf(info->volume_id, 64, L"%ls", volume);
    if (GetDiskFreeSpaceExW(volume, &available, &total, &free_bytes)) {
        info->total_capacity = total.QuadPart;
        info->available_capacity = available.QuadPart;
        info->capacity_available = true;
    }
    if (GetDiskFreeSpaceW(volume, &sectors, &bytes, &free_clusters, &clusters)) {
        info->logical_sector_size = bytes;
    }
    (void)swprintf(device_path, 64, L"%ls", volume);
    device_path[48] = L'\0'; /* Volume query handle, never a writable data handle. */
    device = CreateFileW(device_path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (device == INVALID_HANDLE_VALUE) { info->topology_error = GetLastError(); return info->capacity_available; }
    buffer = calloc(65536, 1);
    if (buffer == NULL) { info->topology_error = ERROR_NOT_ENOUGH_MEMORY; }
    else if (!DeviceIoControl(device, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0,
                               buffer, 65536, &returned, NULL)) { info->topology_error = GetLastError(); }
    else if (returned > 65536 || !dp_volume_extents_parse(buffer, returned, info)) { info->topology_error = ERROR_INVALID_DATA; }
    free(buffer);
    if (!CloseHandle(device)) {
        info->topology_error = GetLastError(); info->topology_available = false;
        info->disk_count = 0; /* Do not continue discovery after a lifecycle failure. */
    }
    for (size_t index = 0; index < info->disk_count; ++index) {
        query_physical(&info->disks[index]);
        if (info->disks[index].metadata_available) { info->device_available = true; }
    }
    return info->capacity_available;
}

bool dp_file_alignment(HANDLE file, uint32_t *logical, uint32_t *physical, uint32_t *mask)
{
    FILE_STORAGE_INFO storage = {0};
    FILE_ALIGNMENT_INFO alignment = {0};
    if (!GetFileInformationByHandleEx(file, FileStorageInfo, &storage, sizeof(storage)) ||
        !GetFileInformationByHandleEx(file, FileAlignmentInfo, &alignment, sizeof(alignment))) {
        return false; /* No guessed geometry or buffered fallback. */
    }
    *logical = storage.LogicalBytesPerSector;
    *physical = storage.PhysicalBytesPerSectorForAtomicity;
    if (storage.PhysicalBytesPerSectorForPerformance > *physical) {
        *physical = storage.PhysicalBytesPerSectorForPerformance;
    }
    if (storage.FileSystemEffectivePhysicalBytesPerSectorForAtomicity > *physical) {
        *physical = storage.FileSystemEffectivePhysicalBytesPerSectorForAtomicity;
    }
    *mask = alignment.AlignmentRequirement;
    return true;
}

bool dp_verify_nvme_volume(wchar_t drive, const wchar_t *volume, dp_physical_disk *disk, uint64_t *capacity, uint32_t *error, uint32_t *cleanup_error)
{
    wchar_t root[]={drive,L':',L'\\',0},current[64],filesystem[32],path[64];
    HANDLE handle=INVALID_HANDLE_VALUE; DWORD returned; VOLUME_DISK_EXTENTS extents;
    unsigned char *metadata=NULL; STORAGE_DEVICE_NUMBER number;
    STORAGE_PROPERTY_QUERY query={0}; bool ok=false;
    memset(disk,0,sizeof(*disk)); *capacity=0; *error=ERROR_NOT_SUPPORTED; *cleanup_error=0;
    if (drive<L'A' || drive>L'Z' || volume==NULL || wcslen(volume)!=49 || wcsncmp(volume,L"\\\\?\\Volume{",11)!=0 || volume[48]!=L'\\' ||
        GetDriveTypeW(root)!=DRIVE_FIXED || !GetVolumeNameForVolumeMountPointW(root,current,64) ||
        CompareStringOrdinal(current,-1,volume,-1,TRUE)!=CSTR_EQUAL) { return false; }
    if (!GetVolumeInformationW(volume,NULL,0,NULL,NULL,NULL,filesystem,32) || CompareStringOrdinal(filesystem,-1,L"NTFS",-1,TRUE)!=CSTR_EQUAL) { return false; }
    (void)swprintf(path,64,L"%ls",volume); path[48]=0;
    handle=CreateFileW(path,0,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if (handle==INVALID_HANDLE_VALUE) { *error=GetLastError(); return false; }
    if (!DeviceIoControl(handle,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,NULL,0,&extents,sizeof(extents),&returned,NULL)) { *error=GetLastError(); goto done_verify_volume; }
    if (returned<offsetof(VOLUME_DISK_EXTENTS,Extents)+sizeof(DISK_EXTENT) || returned>sizeof(extents) || extents.NumberOfDiskExtents!=1 ||
        extents.Extents[0].DiskNumber>65535 || extents.Extents[0].StartingOffset.QuadPart<0 || extents.Extents[0].ExtentLength.QuadPart<=0 ||
        extents.Extents[0].StartingOffset.QuadPart>INT64_MAX-extents.Extents[0].ExtentLength.QuadPart) { goto done_verify_volume; }
    disk->number=extents.Extents[0].DiskNumber; *capacity=(uint64_t)extents.Extents[0].ExtentLength.QuadPart;
    if (!CloseHandle(handle)) { *cleanup_error=*error=GetLastError(); handle=INVALID_HANDLE_VALUE; goto done_verify_volume; }
    handle=INVALID_HANDLE_VALUE;
    (void)swprintf(path,64,L"\\\\.\\PhysicalDrive%lu",(unsigned long)disk->number);
    handle=CreateFileW(path,0,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if (handle==INVALID_HANDLE_VALUE) { *error=GetLastError(); goto done_verify_volume; }
    if (!DeviceIoControl(handle,IOCTL_STORAGE_GET_DEVICE_NUMBER,NULL,0,&number,sizeof(number),&returned,NULL)) { *error=GetLastError(); goto done_verify_volume; }
    if (returned!=sizeof(number) || number.DeviceType!=FILE_DEVICE_DISK || number.DeviceNumber!=disk->number) { *error=ERROR_NOT_SAME_DEVICE; goto done_verify_volume; }
    metadata=calloc(65536,1); if (metadata==NULL) { *error=ERROR_NOT_ENOUGH_MEMORY; goto done_verify_volume; }
    query.PropertyId=StorageDeviceProperty; query.QueryType=PropertyStandardQuery;
    if (!DeviceIoControl(handle,IOCTL_STORAGE_QUERY_PROPERTY,&query,sizeof(query),metadata,65536,&returned,NULL)) { *error=GetLastError(); goto done_verify_volume; }
    if (returned>65536 || !dp_device_descriptor_parse(metadata,returned,disk)) { *error=ERROR_INVALID_DATA; goto done_verify_volume; }
    STORAGE_DEVICE_DESCRIPTOR descriptor; memcpy(&descriptor,metadata,sizeof(descriptor));
    if (descriptor.Version!=sizeof(descriptor) || descriptor.DeviceType!=0 || descriptor.BusType!=BusTypeNvme) { goto done_verify_volume; }
    ok=true; *error=0;
done_verify_volume:
    if (metadata!=NULL) { SecureZeroMemory(metadata,65536); free(metadata); }
    if (handle!=INVALID_HANDLE_VALUE && !CloseHandle(handle)) { *cleanup_error=*error=GetLastError(); ok=false; }
    if (!ok) { disk->metadata_available=false; disk->query_error=*error; }
    return ok;
}
