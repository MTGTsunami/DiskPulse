#include "disk_info.h"
#include "test.h"
#include <winioctl.h>
#include <string.h>
#include "metadata_fixture.h"

int main(void)
{
    unsigned char buffer[512] = {0};
    STORAGE_DEVICE_DESCRIPTOR descriptor = {0};
    dp_physical_disk disk = {0};
    dp_disk_info info = {0};
    DWORD count = 3;
    DISK_EXTENT extents[3] = {0};
    size_t header = offsetof(VOLUME_DISK_EXTENTS, Extents);
    descriptor.Size = sizeof(buffer);
    descriptor.Version = sizeof(descriptor);
    descriptor.ProductIdOffset = 128; descriptor.VendorIdOffset = 160;
    descriptor.ProductRevisionOffset = 192; descriptor.SerialNumberOffset = 224;
    descriptor.BusType = BusTypeNvme;
    memcpy(buffer, &descriptor, sizeof(descriptor));
    memcpy(buffer + 128, "Model \"A\"  ", 12);
    memcpy(buffer + 160, "Vendor", 7);
    memcpy(buffer + 192, "v1.2", 5);
    memcpy(buffer + 224, "PRIVATE_SERIAL", 15);
    CHECK(dp_device_descriptor_parse(buffer, sizeof(buffer), &disk));
    CHECK(strcmp(disk.model, "Vendor Model \"A\"") == 0 && strcmp(disk.firmware, "v1.2") == 0);
    CHECK(strcmp(disk.bus, "NVMe") == 0 && disk.metadata_available);
    CHECK(strstr(disk.model, "PRIVATE_SERIAL") == NULL);
    descriptor.ProductIdOffset = 600;
    memcpy(buffer, &descriptor, sizeof(descriptor));
    CHECK(!dp_device_descriptor_parse(buffer, sizeof(buffer), &disk));
    descriptor.ProductIdOffset = 511; buffer[511] = 'X';
    memcpy(buffer, &descriptor, sizeof(descriptor));
    CHECK(!dp_device_descriptor_parse(buffer, sizeof(buffer), &disk));
    CHECK(!dp_device_descriptor_parse(buffer, 8, &disk));
    CHECK(!dp_device_descriptor_parse(NULL, 0, &disk));
    CHECK(strcmp(dp_bus_name(999), "Unknown") == 0);
    memset(buffer, 0, sizeof(buffer));
    memcpy(buffer, &count, sizeof(count));
    extents[0].DiskNumber = 2; extents[1].DiskNumber = 3; extents[2].DiskNumber = 2;
    memcpy(buffer + header, extents, sizeof(extents));
    CHECK(dp_volume_extents_parse(buffer, header + sizeof(extents), &info));
    CHECK(info.topology_available && info.disk_count == 2 && info.disks[0].number == 2 && info.disks[1].number == 3);
    CHECK(!dp_volume_extents_parse(buffer, header + sizeof(extents) - 1, &info));
    count = UINT32_MAX; memcpy(buffer, &count, sizeof(count));
    CHECK(!dp_volume_extents_parse(buffer, sizeof(buffer), &info));
    count = DP_MAX_DISKS + 1;
    memset(buffer, 0, sizeof(buffer));
    memcpy(buffer, &count, sizeof(count));
    for (DWORD index = 0; index < count; ++index) {
        DISK_EXTENT extent = {0};
        extent.DiskNumber = index;
        memcpy(buffer + header + (size_t)index * sizeof(extent), &extent, sizeof(extent));
    }
    CHECK(dp_volume_extents_parse(buffer, header + (size_t)count * sizeof(DISK_EXTENT), &info));
    CHECK(info.disk_count == DP_MAX_DISKS && info.topology_truncated);
    CHECK(!dp_disk_info_query(L'?', &info));
    CHECK(!info.capacity_available && !info.device_available && info.disk_count == 0);
    CHECK(!dp_disk_info_query_volume(L'C', L"\\\\remote\\share", &info));
    for (unsigned int scenario=0; scenario<4; ++scenario) {
        memset(&metadata_fake,0,sizeof(metadata_fake)); memset(&disk,0,sizeof(disk)); disk.number=1;
        metadata_fake.denied=scenario==1; metadata_fake.query_failed=scenario==2; metadata_fake.close_failed=scenario==3;
        query_physical(&disk);
        CHECK(!metadata_fake.unsafe && metadata_fake.opens==1 && metadata_fake.closes==(scenario==1 ? 0U : 1U));
        CHECK(disk.metadata_available==(scenario==0));
        if (scenario==3) { CHECK(disk.query_error==ERROR_INVALID_HANDLE); }
    }
    memset(&metadata_fake,0,sizeof(metadata_fake)); metadata_fake.close_failed=true;
    CHECK(dp_disk_info_query_volume(L'F',L"\\\\?\\Volume{12345678-1234-1234-1234-123456789abc}\\",&info));
    CHECK(!metadata_fake.unsafe && metadata_fake.opens==1 && metadata_fake.closes==1);
    CHECK(!info.topology_available && info.disk_count==0 && info.topology_error==ERROR_INVALID_HANDLE);
    for (unsigned int scenario=0; scenario<10; ++scenario) {
        memset(&metadata_fake,0,sizeof(metadata_fake)); uint64_t capacity; uint32_t error,cleanup_error;
        if (scenario==1) { metadata_fake.removable=true; }
        if (scenario==2) { metadata_fake.remote=true; }
        if (scenario==3) { metadata_fake.wrong_filesystem=true; }
        if (scenario==4) { metadata_fake.multiple_extents=true; }
        if (scenario==5) { metadata_fake.wrong_number=true; }
        if (scenario==6) { metadata_fake.bus=BusTypeSata; }
        if (scenario==7) { metadata_fake.unknown_bus=true; }
        if (scenario==8) { metadata_fake.close_failed=true; }
        if (scenario==9) { metadata_fake.query_failed=true; }
        bool verified=dp_verify_nvme_volume(L'F',L"\\\\?\\Volume{12345678-1234-1234-1234-123456789abc}\\",&disk,&capacity,&error,&cleanup_error);
        CHECK(verified==(scenario==0) && !metadata_fake.unsafe);
        if (scenario==0) { CHECK(disk.number==1 && disk.metadata_available && capacity==1073741824 && metadata_fake.opens==2 && metadata_fake.closes==2); }
        if (scenario>=1 && scenario<=3) { CHECK(metadata_fake.opens==0); }
        if (scenario==8) { CHECK(cleanup_error==ERROR_INVALID_HANDLE); }
    }
    return EXIT_SUCCESS;
}
