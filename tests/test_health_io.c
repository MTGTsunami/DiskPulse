/* Query-boundary substitutes exercise the actual health collector without opening
 * a device. There are no test substitutes in the production executable. */
#include "health.h"
#include "nvme_compat.h"
#include "utils.h"
#include "test.h"
#include "health_fixture.h"

enum mode { SUCCESS, ACCESS_DENIED, SATA, SMART_UNSUPPORTED, BAD_DESCRIPTOR, SMALL_ERROR_LOG, WRONG_NUMBER, OVERSIZED_METADATA,
    NO_NAMESPACE_SMART, IDENTIFY_FAILED, SMART_INVALID_PARAMETER, SMART_ACCESS_DENIED };
static struct { enum mode mode; unsigned int protocol_calls, opens, closes, namespace_calls, number_calls; bool unsafe, fail_close;
    bool temperature_only, post_number_mismatch, zero_temperature, invalid_temperature;
} fake;
static HANDLE fake_open(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                         DWORD disposition, DWORD flags, HANDLE template_file)
{
    (void)share; (void)security; (void)flags; (void)template_file;
    ++fake.opens;
    if (access != 0 || disposition != OPEN_EXISTING || wcscmp(path, L"\\\\.\\PhysicalDrive0") != 0) { fake.unsafe = true; }
    if (fake.mode == ACCESS_DENIED) { SetLastError(ERROR_ACCESS_DENIED); return INVALID_HANDLE_VALUE; }
    return (HANDLE)(uintptr_t)1;
}
static BOOL fake_control(HANDLE handle, DWORD ioctl, LPVOID input, DWORD input_size,
                         LPVOID output, DWORD output_size, LPDWORD returned, LPOVERLAPPED overlapped)
{
    (void)handle;
    if (overlapped != NULL) { fake.unsafe = true; }
    if (ioctl == IOCTL_STORAGE_GET_DEVICE_NUMBER) {
        ++fake.number_calls;
        STORAGE_DEVICE_NUMBER number = {FILE_DEVICE_DISK, 0, fake.mode == SUCCESS ? 0 : UINT32_MAX};
        if (fake.mode == WRONG_NUMBER || (fake.post_number_mismatch && fake.number_calls>1)) { number.DeviceNumber = 99; }
        if (input != NULL || input_size != 0 || output_size != sizeof(number)) { fake.unsafe = true; return FALSE; }
        memcpy(output, &number, sizeof(number)); *returned = sizeof(number); return TRUE;
    }
    if (ioctl != IOCTL_STORAGE_QUERY_PROPERTY || input_size < 8) { fake.unsafe = true; return FALSE; }
    DWORD header[2]; memcpy(header, input, sizeof(header));
    if (header[1] != PropertyStandardQuery) { fake.unsafe = true; return FALSE; }
    if (header[0] == StorageDeviceProperty) {
        STORAGE_DEVICE_DESCRIPTOR descriptor = {0};
        if (output_size != 65536) { fake.unsafe = true; return FALSE; }
        descriptor.Size = 256; descriptor.Version = sizeof(descriptor);
        descriptor.BusType = fake.mode == SATA ? BusTypeSata : BusTypeNvme;
        descriptor.ProductIdOffset = 128; descriptor.ProductRevisionOffset = 160;
        memset(output, 0, 256); memcpy(output, &descriptor, sizeof(descriptor));
        memcpy((unsigned char *)output + 128, "Synthetic NVMe", 15); memcpy((unsigned char *)output + 160, "FW1", 4);
        *returned = fake.mode == OVERSIZED_METADATA ? 65537 : 256; return TRUE;
    }
    STORAGE_PROTOCOL_SPECIFIC_DATA protocol;
    if (input_size < 48) { fake.unsafe = true; return FALSE; }
    memcpy(&protocol, (unsigned char *)input + 8, sizeof(protocol));
    ++fake.protocol_calls;
    if (fake.temperature_only && (protocol.DataType!=NVMeDataTypeLogPage || protocol.ProtocolDataRequestValue!=2 || header[0]!=49)) { fake.unsafe=true; return FALSE; }
    if (header[0]==50) { ++fake.namespace_calls; }
    if (protocol.ProtocolType != ProtocolTypeNvme ||
        (header[0] != 49 && header[0] != 50) || protocol.ProtocolDataOffset != 40 ||
        protocol.ProtocolDataRequestSubValue != 0 || protocol.ProtocolDataRequestSubValue2 != 0 || protocol.ProtocolDataRequestSubValue3 != 0) {
        fake.unsafe = true; return FALSE;
    }
    if (protocol.DataType == NVMeDataTypeIdentify) {
        if (header[0] != 49 || protocol.ProtocolDataRequestValue != 1 || protocol.ProtocolDataRequestSubValue4 != 0 || protocol.ProtocolDataLength != 4096) {
            fake.unsafe = true; return FALSE;
        }
    } else if (protocol.DataType == NVMeDataTypeLogPage) {
        if ((protocol.ProtocolDataRequestValue != 1 && protocol.ProtocolDataRequestValue != 2) ||
            protocol.ProtocolDataRequestSubValue4 != 1 || protocol.ProtocolDataLength != 512) { fake.unsafe = true; return FALSE; }
        if (protocol.ProtocolDataRequestValue == 1 && header[0] != 49) { fake.unsafe = true; return FALSE; }
    } else { fake.unsafe = true; return FALSE; }
    if (output_size != input_size || input_size != 48 + protocol.ProtocolDataLength) { fake.unsafe = true; return FALSE; }
    if (fake.mode==IDENTIFY_FAILED && protocol.DataType==NVMeDataTypeIdentify) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    if ((fake.mode == SMART_UNSUPPORTED || fake.mode>=NO_NAMESPACE_SMART) && protocol.DataType == NVMeDataTypeLogPage && protocol.ProtocolDataRequestValue == 2 && header[0] == 49) {
        SetLastError(fake.mode==SMART_INVALID_PARAMETER ? ERROR_INVALID_PARAMETER : fake.mode==SMART_ACCESS_DENIED ? ERROR_ACCESS_DENIED : ERROR_NOT_SUPPORTED); return FALSE;
    }
    DWORD descriptor_header[2] = {48, 48}; memcpy(output, descriptor_header, 8);
    unsigned char *payload = (unsigned char *)output + 48;
    if (protocol.DataType == NVMeDataTypeIdentify) {
        fixture_identify(payload); if (fake.mode == SMALL_ERROR_LOG) { payload[262] = 0; }
        if (fake.mode==SMART_UNSUPPORTED || fake.mode==SMART_INVALID_PARAMETER || fake.mode==SMART_ACCESS_DENIED) { payload[261]=1; }
    } else if (protocol.ProtocolDataRequestValue == 2) {
        fixture_smart(payload);
        if (fake.zero_temperature) { payload[1]=payload[2]=0; }
        if (fake.invalid_temperature) { payload[1]=payload[2]=255; }
        if (fake.mode == BAD_DESCRIPTOR) { memset(output, 0, 4); }
    } else { memset(payload, 0, 512); }
    *returned = input_size; return TRUE;
}
static BOOL fake_close(HANDLE handle) { (void)handle; ++fake.closes; if (fake.fail_close) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; } return TRUE; }

#define CreateFileW fake_open
#define DeviceIoControl fake_control
#define CloseHandle fake_close
#include "../src/health_io.c"

int main(void)
{
    dp_health_report *report = calloc(1, sizeof(*report));
    dp_health_options options = {0};
    CHECK(report != NULL);
    for (int mode = SUCCESS; mode <= SMART_ACCESS_DENIED; ++mode) {
        memset(&fake, 0, sizeof(fake)); fake.mode = (enum mode)mode;
        dp_health_collect(&options, report);
        CHECK(!fake.unsafe && fake.opens == 1 && report->device_count == 1);
        CHECK(fake.closes==(mode==ACCESS_DENIED ? 0U : 1U));
        if (mode>=NO_NAMESPACE_SMART) {
            CHECK(fake.namespace_calls==0 && report->exit_code==DP_EXIT_INCOMPLETE && report->devices[0].smart_query.state!=DP_HEALTH_AVAILABLE);
            CHECK(fake.protocol_calls==(mode==IDENTIFY_FAILED ? 2U : 3U));
        } else if (mode == WRONG_NUMBER || mode == OVERSIZED_METADATA) {
            CHECK(report->exit_code == DP_EXIT_INCOMPLETE && fake.protocol_calls == 0);
            CHECK(report->devices[0].smart_query.windows_error == ERROR_INVALID_DATA);
        } else if (mode == ACCESS_DENIED) {
            CHECK(report->exit_code == DP_EXIT_INCOMPLETE && fake.protocol_calls == 0);
            CHECK(report->devices[0].access_error == ERROR_ACCESS_DENIED && report->devices[0].assessment == DP_HEALTH_INSUFFICIENT);
        } else if (mode == SATA) {
            CHECK(fake.protocol_calls == 0 && report->devices[0].smart_query.state == DP_HEALTH_UNSUPPORTED && !report->devices[0].smart_query.attempted);
        } else if (mode == BAD_DESCRIPTOR) {
            CHECK(report->devices[0].smart_query.state == DP_HEALTH_INVALID && report->exit_code == DP_EXIT_INCOMPLETE);
        } else {
            CHECK(report->exit_code == 0 && report->devices[0].assessment == DP_HEALTH_NO_WARNINGS);
            if (mode == SMART_UNSUPPORTED) { CHECK(fake.namespace_calls==1 && fake.protocol_calls==4 && report->devices[0].smart_query.property == 50 && report->devices[0].smart_query.adapter_error == ERROR_NOT_SUPPORTED); }
            if (mode == SMALL_ERROR_LOG) { CHECK(report->devices[0].error_query.state == DP_HEALTH_UNSUPPORTED && !report->devices[0].error_query.attempted && fake.protocol_calls == 2); }
        }
    }
    memset(&fake,0,sizeof(fake)); fake.fail_close=true;
    dp_health_collect(&options,report);
    CHECK(fake.closes==1 && report->exit_code==DP_EXIT_IO && report->devices[0].cleanup_error==ERROR_INVALID_HANDLE);
    dp_physical_disk expected={0}; dp_health_temperature temperature;
    expected.metadata_available=true;
    (void)snprintf(expected.bus,sizeof(expected.bus),"NVMe");
    (void)snprintf(expected.model,sizeof(expected.model),"Synthetic NVMe");
    (void)snprintf(expected.firmware,sizeof(expected.firmware),"FW1");
    for (unsigned int scenario=0; scenario<10; ++scenario) {
        memset(&fake,0,sizeof(fake)); fake.temperature_only=true;
        if (scenario==1) { fake.mode=WRONG_NUMBER; }
        if (scenario==2) { fake.post_number_mismatch=true; }
        if (scenario==3) { fake.mode=SMART_UNSUPPORTED; }
        if (scenario==4) { fake.zero_temperature=true; }
        if (scenario==5) { fake.invalid_temperature=true; }
        if (scenario==6) { fake.fail_close=true; }
        if (scenario==7) { fake.mode=BAD_DESCRIPTOR; }
        if (scenario==8) { fake.mode=ACCESS_DENIED; }
        if (scenario==9) { (void)snprintf(expected.model,sizeof(expected.model),"Wrong SSD"); }
        bool ok=dp_health_temperature_query(&expected,&temperature);
        CHECK(ok==(scenario==0) && !fake.unsafe && fake.opens==1 && fake.namespace_calls==0 && fake.protocol_calls<=1);
        CHECK(fake.closes==(scenario==8 ? 0U : 1U));
        if (scenario==0) { CHECK(temperature.identity_verified && temperature.value_reported && temperature.kelvin==300 && fake.protocol_calls==1 && fake.number_calls==2); }
        if (scenario==1 || scenario==9) { CHECK(fake.protocol_calls==0 && !temperature.identity_verified); }
        if (scenario==2) { CHECK(!temperature.identity_verified && temperature.windows_error==ERROR_NOT_SAME_DEVICE); }
        if (scenario==3 || scenario==7 || scenario==8) { CHECK(!temperature.value_reported); }
        if (scenario==4 || scenario==5) { CHECK(temperature.value_reported && temperature.state!=DP_HEALTH_AVAILABLE); }
        if (scenario==6) { CHECK(temperature.cleanup_error==ERROR_INVALID_HANDLE); }
    }
    memset(&fake,0,sizeof(fake)); expected.metadata_available=false;
    CHECK(!dp_health_temperature_query(&expected,&temperature) && fake.opens==0);
    free(report);
    (void)puts("HEALTH_QUERY_TEST_WRITES=0 (all device calls substituted)");
    return EXIT_SUCCESS;
}
