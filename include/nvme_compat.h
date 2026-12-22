#ifndef DISKPULSE_NVME_COMPAT_H
#define DISKPULSE_NVME_COMPAT_H

#include <windows.h>
#include <winioctl.h>
#include <nvme.h>
#include <stddef.h>

/* Windows SDK ABI, checked against Microsoft Learn winioctl/nvme references.
 * Installed MinGW exposes these types; no replacement bitfields or ABI guesses.
 * Wire parsers use byte offsets and never dereference driver buffers as structs.
 * Thermal fields 216..231 are from NVMe 1.3d; this SDK's older SMART struct calls
 * that region reserved, so no SDK thermal member names are assumed. */
_Static_assert(sizeof(DWORD) == 4, "Windows DWORD ABI");
_Static_assert(sizeof(STORAGE_PROTOCOL_TYPE) == 4 && sizeof(STORAGE_PROPERTY_ID) == 4, "Windows enum ABI");
_Static_assert(_Alignof(STORAGE_PROTOCOL_SPECIFIC_DATA) == 4 && _Alignof(STORAGE_PROTOCOL_DATA_DESCRIPTOR) == 4, "Protocol structure alignment");
_Static_assert(sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA) == 40, "Protocol-specific ABI");
_Static_assert(sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR) == 48, "Protocol descriptor ABI");
_Static_assert(sizeof(STORAGE_PROTOCOL_DATA_SUBVALUE_GET_LOG_PAGE) == 4, "Get Log Page subvalue ABI");
_Static_assert(offsetof(STORAGE_PROPERTY_QUERY, AdditionalParameters) == 8, "Query prefix ABI");
_Static_assert(offsetof(STORAGE_PROTOCOL_DATA_DESCRIPTOR, ProtocolSpecificData) == 8, "Descriptor prefix ABI");
_Static_assert(offsetof(STORAGE_PROTOCOL_SPECIFIC_DATA, ProtocolDataOffset) == 16, "Data offset ABI");
_Static_assert(offsetof(STORAGE_PROTOCOL_SPECIFIC_DATA, ProtocolDataLength) == 20, "Data length ABI");
_Static_assert(offsetof(STORAGE_PROTOCOL_SPECIFIC_DATA, ProtocolDataRequestSubValue4) == 36, "RAE ABI");
_Static_assert(StorageAdapterProtocolSpecificProperty == 49 && StorageDeviceProtocolSpecificProperty == 50, "Property IDs");
_Static_assert(ProtocolTypeNvme == 3 && NVMeDataTypeIdentify == 1 && NVMeDataTypeLogPage == 2, "Protocol constants");
_Static_assert(sizeof(NVME_HEALTH_INFO_LOG) == 512, "SMART wire size");
_Static_assert(sizeof(NVME_ERROR_INFO_LOG) == 64, "Error entry wire size");
_Static_assert(sizeof(NVME_IDENTIFY_CONTROLLER_DATA) == 4096, "Identify wire size");
_Static_assert(offsetof(NVME_IDENTIFY_CONTROLLER_DATA, VER) == 80, "Identify version offset");
_Static_assert(offsetof(NVME_IDENTIFY_CONTROLLER_DATA, ELPE) == 262, "Identify ELPE offset");
_Static_assert(offsetof(NVME_IDENTIFY_CONTROLLER_DATA, WCTEMP) == 266, "Identify threshold offset");
_Static_assert(offsetof(NVME_IDENTIFY_CONTROLLER_DATA, HCTMA) == 322, "Identify HCTMA offset");
_Static_assert(offsetof(NVME_HEALTH_INFO_LOG, DataUnitRead) == 32, "SMART counters offset");
_Static_assert(offsetof(NVME_HEALTH_INFO_LOG, TemperatureSensor1) == 200, "Sensor offset");

#endif
