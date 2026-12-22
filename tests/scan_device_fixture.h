#include "scan.h"
#include "utils.h"
#include "test.h"
#include <winioctl.h>
#include <string.h>

static struct {
    unsigned int opens, reads, seeks, closes, controls, allocations, fail_allocation;
    bool unsafe, volume, denied, mismatch, multiple, bad_geometry, no_metadata, bad_version;
    bool resolve_failure, fail_number, bad_number_reply, fail_length, fail_alignment, close_failure, fail_frequency;
    bool unknown_bus;
    bool fail_large_reads;
    bool move_during_temperature;
    unsigned int temperature_calls;
    uint64_t capacity, smallest_read, largest_read_end;
    STORAGE_BUS_TYPE bus; uint64_t offset; wchar_t attempted_path[128];
} fake;
static const wchar_t *volume_name = L"\\\\?\\Volume{12345678-1234-1234-1234-123456789abc}\\";
static HANDLE fake_open(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security, DWORD creation, DWORD flags, HANDLE template_file)
{
    (void)security; (void)template_file; ++fake.opens;
    (void)swprintf(fake.attempted_path,128,L"%ls",path);
    if (access != GENERIC_READ || share != (FILE_SHARE_READ | FILE_SHARE_WRITE) || creation != OPEN_EXISTING || flags != FILE_FLAG_NO_BUFFERING ||
        (!fake.volume && wcscmp(path, L"\\\\.\\PhysicalDrive1") != 0) ||
        (fake.volume && wcscmp(path,L"\\\\?\\Volume{12345678-1234-1234-1234-123456789abc}") != 0)) { fake.unsafe = true; }
    if (fake.denied) { SetLastError(ERROR_ACCESS_DENIED); return INVALID_HANDLE_VALUE; }
    return (HANDLE)(uintptr_t)1;
}
static BOOL fake_ioctl(HANDLE file, DWORD code, LPVOID input, DWORD input_length, LPVOID output, DWORD capacity, LPDWORD returned, LPOVERLAPPED overlapped)
{
    (void)file; ++fake.controls; if (overlapped != NULL) { fake.unsafe = true; }
    if (code == IOCTL_STORAGE_GET_DEVICE_NUMBER) {
        STORAGE_DEVICE_NUMBER number = {FILE_DEVICE_DISK, fake.mismatch ? 99U : 1U, fake.volume ? 3U : 0U};
        if (fake.fail_number) { SetLastError(ERROR_IO_DEVICE); return FALSE; }
        if (input != NULL || input_length != 0 || capacity != sizeof(number)) { fake.unsafe = true; return FALSE; }
        memcpy(output, &number, sizeof(number)); *returned=fake.bad_number_reply ? 1U : sizeof(number); return TRUE;
    }
    if (code == IOCTL_DISK_GET_LENGTH_INFO) {
        GET_LENGTH_INFORMATION length; length.Length.QuadPart=(LONGLONG)(fake.capacity ? fake.capacity : DP_MIB);
        if (fake.fail_length) { SetLastError(ERROR_IO_DEVICE); return FALSE; }
        if (input != NULL || input_length != 0 || capacity != sizeof(length)) { fake.unsafe = true; return FALSE; }
        memcpy(output, &length, sizeof(length)); *returned=sizeof(length); return TRUE;
    }
    if (code == IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS) {
        VOLUME_DISK_EXTENTS extents = {0}; extents.NumberOfDiskExtents = fake.multiple ? 2U : 1U;
        extents.Extents[0].DiskNumber=1; extents.Extents[0].StartingOffset.QuadPart=1048576;
        extents.Extents[0].ExtentLength.QuadPart=1048576;
        if (!fake.volume || input != NULL || input_length != 0 || capacity != sizeof(extents)) { fake.unsafe = true; return FALSE; }
        memcpy(output,&extents,sizeof(extents)); *returned=sizeof(extents); return TRUE;
    }
    if (code == IOCTL_STORAGE_QUERY_PROPERTY) {
        STORAGE_PROPERTY_QUERY query;
        if (input_length != sizeof(query)) { fake.unsafe = true; return FALSE; }
        memcpy(&query,input,sizeof(query));
        if (query.QueryType != PropertyStandardQuery) { fake.unsafe = true; return FALSE; }
        if (query.PropertyId == StorageAccessAlignmentProperty) {
            if (fake.fail_alignment) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
            STORAGE_ACCESS_ALIGNMENT_DESCRIPTOR alignment = {0};
            alignment.Version=alignment.Size=sizeof(alignment); alignment.BytesPerLogicalSector=fake.bad_geometry ? 0U : 512U; alignment.BytesPerPhysicalSector=4096;
            if (capacity != sizeof(alignment)) { fake.unsafe = true; return FALSE; }
            memcpy(output,&alignment,sizeof(alignment)); *returned=sizeof(alignment); return TRUE;
        }
        if (query.PropertyId == StorageDeviceProperty) {
            STORAGE_DEVICE_DESCRIPTOR descriptor = {0};
            if (fake.no_metadata) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
            descriptor.Size=sizeof(descriptor); descriptor.Version=fake.bad_version ? 0U : sizeof(descriptor);
            descriptor.BusType=fake.unknown_bus ? BusTypeUnknown : (fake.bus != BusTypeUnknown ? fake.bus : BusTypeNvme);
            if (capacity != 65536) { fake.unsafe=true; return FALSE; }
            memcpy(output,&descriptor,sizeof(descriptor)); *returned=sizeof(descriptor); return TRUE;
        }
    }
    fake.unsafe = true; SetLastError(ERROR_INVALID_FUNCTION); return FALSE;
}
static BOOL fake_seek(HANDLE file, LARGE_INTEGER position, PLARGE_INTEGER resulting, DWORD method)
{
    (void)file; (void)resulting; ++fake.seeks;
    if (method != FILE_BEGIN || position.QuadPart < 0) { fake.unsafe=true; return FALSE; }
    fake.offset=(uint64_t)position.QuadPart; return TRUE;
}
static BOOL fake_read_file(HANDLE file, LPVOID buffer, DWORD length, LPDWORD bytes, LPOVERLAPPED overlapped)
{
    (void)file;
    uint64_t capacity=fake.capacity ? fake.capacity : DP_MIB;
    if (fake.offset > capacity || length > capacity-fake.offset || overlapped != NULL || (uintptr_t)buffer % 4096 != 0) { fake.unsafe=true; return FALSE; }
    if (fake.reads==0 || fake.offset<fake.smallest_read) { fake.smallest_read=fake.offset; }
    if (fake.offset+length>fake.largest_read_end) { fake.largest_read_end=fake.offset+length; }
    ++fake.reads;
    if (fake.fail_large_reads && length>512) { *bytes=0; SetLastError(ERROR_CRC); return FALSE; }
    memset(buffer,0x42,length); *bytes=length; return TRUE;
}
static BOOL fake_close(HANDLE handle) { (void)handle; ++fake.closes; if (fake.close_failure) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; } return TRUE; }
static UINT fake_type(LPCWSTR root) { (void)root; return DRIVE_FIXED; }
static DWORD fake_dos(LPCWSTR name, LPWSTR buffer, DWORD capacity)
{ (void)name; if (fake.resolve_failure) { SetLastError(ERROR_FILE_NOT_FOUND); return 0; } (void)swprintf(buffer,capacity,L"\\Device\\HarddiskVolume4"); return (DWORD)wcslen(buffer)+1; }
static BOOL fake_volume(LPCWSTR root, LPWSTR buffer, DWORD capacity)
{ (void)root; (void)swprintf(buffer,capacity,L"%ls",volume_name); return TRUE; }
static void *fake_calloc(size_t count, size_t size)
{ ++fake.allocations; return fake.allocations == fake.fail_allocation ? NULL : calloc(count,size); }
static BOOL fake_frequency(LARGE_INTEGER *frequency)
{ if (fake.fail_frequency) { return FALSE; } return QueryPerformanceFrequency(frequency); }
static bool fake_health_temperature(const dp_physical_disk *expected, dp_health_temperature *result)
{
    ++fake.temperature_calls;
    if (expected->number!=1 || strcmp(expected->bus,"NVMe")!=0 || !expected->metadata_available) { fake.unsafe=true; }
    memset(result,0,sizeof(*result)); result->state=DP_HEALTH_AVAILABLE; result->kelvin=300;
    result->identity_verified=result->value_reported=true; result->property=49;
    if (fake.move_during_temperature) { fake.mismatch=true; }
    return true;
}

#define CreateFileW fake_open
#define DeviceIoControl fake_ioctl
#define SetFilePointerEx fake_seek
#define ReadFile fake_read_file
#define CloseHandle fake_close
#define GetDriveTypeW fake_type
#define QueryDosDeviceW fake_dos
#define GetVolumeNameForVolumeMountPointW fake_volume
#define QueryPerformanceFrequency fake_frequency
#define dp_health_temperature_query fake_health_temperature
#define calloc fake_calloc
#include "../src/scan_device.c"
#undef calloc

