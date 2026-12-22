#ifndef DISKPULSE_DISK_INFO_H
#define DISKPULSE_DISK_INFO_H

#include <stdbool.h>
#include <stdint.h>
#include <wchar.h>
#include <windows.h>
#include <stddef.h>

#define DP_MAX_DISKS 16
typedef struct dp_physical_disk {
    uint32_t number;
    char model[256];
    char firmware[64];
    char bus[32];
    bool metadata_available;
    uint32_t query_error;
} dp_physical_disk;

typedef struct dp_disk_info {
    wchar_t drive;
    wchar_t model[256];
    wchar_t bus_type[64];
    uint32_t logical_sector_size;
    uint32_t physical_sector_size;
    uint64_t total_capacity;
    uint64_t available_capacity;
    bool alignment_available;
    bool capacity_available;
    bool device_available;
    wchar_t volume_id[64];
    dp_physical_disk disks[DP_MAX_DISKS];
    size_t disk_count;
    bool topology_available;
    bool topology_truncated;
    uint32_t topology_error;
} dp_disk_info;

/* Metadata-only handles request access 0, never write access. Missing data does
 * not disable benchmarks; authoritative I/O alignment comes from the owned file. */
bool dp_disk_info_query(wchar_t drive, dp_disk_info *info);
bool dp_disk_info_query_volume(wchar_t drive, const wchar_t *volume, dp_disk_info *info);
bool dp_device_descriptor_parse(const void *data, size_t size, dp_physical_disk *disk);
bool dp_volume_extents_parse(const void *data, size_t size, dp_disk_info *info);
const char *dp_bus_name(unsigned int type);
/* Strict verification target qualification; returns metadata, never a raw HANDLE. */
bool dp_verify_nvme_volume(wchar_t drive, const wchar_t *volume, dp_physical_disk *disk, uint64_t *capacity, uint32_t *error, uint32_t *cleanup_error);
bool dp_file_alignment(HANDLE file, uint32_t *logical, uint32_t *physical,
                        uint32_t *mask);

#endif
