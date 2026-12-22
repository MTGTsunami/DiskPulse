#ifndef DISKPULSE_METADATA_FIXTURE_H
#define DISKPULSE_METADATA_FIXTURE_H
#include "disk_info.h"
#include <winioctl.h>
#include <string.h>
static struct { unsigned int opens, closes; bool denied, query_failed, close_failed, unsafe;
    bool removable, remote, wrong_filesystem, multiple_extents, wrong_number, unknown_bus; STORAGE_BUS_TYPE bus;
} metadata_fake;
static HANDLE metadata_open(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security, DWORD creation, DWORD flags, HANDLE template_file)
{
    (void)security; (void)template_file; ++metadata_fake.opens;
    if (access!=0 || share!=(FILE_SHARE_READ|FILE_SHARE_WRITE) || creation!=OPEN_EXISTING || flags!=0 ||
        (wcscmp(path,L"\\\\.\\PhysicalDrive1")!=0 && wcscmp(path,L"\\\\?\\Volume{12345678-1234-1234-1234-123456789abc}")!=0)) { metadata_fake.unsafe=true; }
    if (metadata_fake.denied) { SetLastError(ERROR_ACCESS_DENIED); return INVALID_HANDLE_VALUE; }
    return (HANDLE)(uintptr_t)1;
}
static BOOL metadata_control(HANDLE handle, DWORD code, LPVOID input, DWORD input_size, LPVOID output, DWORD capacity, LPDWORD returned, LPOVERLAPPED overlapped)
{
    (void)handle;
    if (overlapped!=NULL) { metadata_fake.unsafe=true; return FALSE; }
    if (metadata_fake.query_failed) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    if (code==IOCTL_STORAGE_GET_DEVICE_NUMBER) {
        STORAGE_DEVICE_NUMBER number={FILE_DEVICE_DISK,metadata_fake.wrong_number ? 99U : 1U,0};
        if (capacity!=sizeof(number) || input!=NULL || input_size!=0) { metadata_fake.unsafe=true; return FALSE; }
        memcpy(output,&number,sizeof(number)); *returned=sizeof(number); return TRUE;
    }
    if (code==IOCTL_STORAGE_QUERY_PROPERTY) {
        STORAGE_PROPERTY_QUERY query;
        if (input_size!=sizeof(query) || capacity!=65536) { metadata_fake.unsafe=true; return FALSE; }
        memcpy(&query,input,sizeof(query));
        if (query.PropertyId!=StorageDeviceProperty || query.QueryType!=PropertyStandardQuery) { metadata_fake.unsafe=true; return FALSE; }
        STORAGE_DEVICE_DESCRIPTOR descriptor={0}; descriptor.Size=descriptor.Version=sizeof(descriptor);
        descriptor.BusType=metadata_fake.unknown_bus ? BusTypeUnknown : metadata_fake.bus ? metadata_fake.bus : BusTypeNvme;
        memcpy(output,&descriptor,sizeof(descriptor)); *returned=sizeof(descriptor); return TRUE;
    }
    if (code==IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS && input==NULL && input_size==0) {
        VOLUME_DISK_EXTENTS extents={0}; extents.NumberOfDiskExtents=metadata_fake.multiple_extents ? 2U : 1U; extents.Extents[0].DiskNumber=1;
        extents.Extents[0].StartingOffset.QuadPart=1048576; extents.Extents[0].ExtentLength.QuadPart=1073741824;
        if (capacity<sizeof(extents)) { metadata_fake.unsafe=true; return FALSE; }
        memcpy(output,&extents,sizeof(extents)); *returned=sizeof(extents); return TRUE;
    }
    metadata_fake.unsafe=true; SetLastError(ERROR_NOT_SUPPORTED); return FALSE;
}
static BOOL metadata_close(HANDLE handle)
{ (void)handle; ++metadata_fake.closes; if (metadata_fake.close_failed) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; } return TRUE; }
static BOOL metadata_space(LPCWSTR path, PULARGE_INTEGER available, PULARGE_INTEGER total, PULARGE_INTEGER free_bytes)
{ (void)path; available->QuadPart=free_bytes->QuadPart=total->QuadPart=1048576; return TRUE; }
static BOOL metadata_geometry(LPCWSTR path, LPDWORD sectors, LPDWORD bytes, LPDWORD free_clusters, LPDWORD clusters)
{ (void)path; *sectors=8; *bytes=512; *free_clusters=*clusters=256; return TRUE; }
static UINT metadata_drive_type(LPCWSTR root)
{ (void)root; return metadata_fake.removable ? DRIVE_REMOVABLE : metadata_fake.remote ? DRIVE_REMOTE : DRIVE_FIXED; }
static BOOL metadata_volume(LPCWSTR root,LPWSTR volume,DWORD capacity)
{ (void)root; (void)swprintf(volume,capacity,L"\\\\?\\Volume{12345678-1234-1234-1234-123456789abc}\\"); return TRUE; }
static BOOL metadata_filesystem(LPCWSTR root,LPWSTR label,DWORD label_size,LPDWORD serial,LPDWORD component,LPDWORD flags,LPWSTR filesystem,DWORD size)
{
    (void)root;(void)label;(void)label_size;(void)serial;(void)component;(void)flags;
    (void)swprintf(filesystem,size,L"%ls",metadata_fake.wrong_filesystem ? L"ReFS" : L"NTFS"); return TRUE;
}
#define CreateFileW metadata_open
#define DeviceIoControl metadata_control
#define CloseHandle metadata_close
#define GetDiskFreeSpaceExW metadata_space
#define GetDiskFreeSpaceW metadata_geometry
#define GetDriveTypeW metadata_drive_type
#define GetVolumeNameForVolumeMountPointW metadata_volume
#define GetVolumeInformationW metadata_filesystem
#include "../src/disk_info.c"
#endif
