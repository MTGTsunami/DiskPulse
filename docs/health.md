# NVMe health diagnostics

[Documentation](README.md) · [Query restrictions](../SECURITY.md#nvme-health-queries)

Use `--health` to read device-reported NVMe SMART data, temperatures, endurance
estimates and recent errors. It needs no benchmark file or write confirmation.
A drive letter selects the underlying device. The controller can report activity
from other volumes and namespaces.

Windows and the driver must expose the NVMe protocol queries. ATA, SATA and
devices behind bridges may show identification information without SMART data.
Use [scanning](scan.md) to check logical readability or [verification](integrity.md)
to compare known data written to a new test file.

## Commands and target selection

Run from the repository root after [building](building.md). Choose one query
using a drive letter, the current Windows disk number or all discovered disks.

```powershell
$drive = Read-Host 'Drive letter'
.\build\mingw-release\diskpulse.exe --health --drive $drive --json
```

```powershell
$disk = Read-Host 'Windows disk number'
.\build\mingw-release\diskpulse.exe --health --disk $disk --csv
```

```powershell
.\build\mingw-release\diskpulse.exe --health --all-disks
```

Exactly one target selector is required. Disk numbers are unsigned decimal 0-65535.
Only `--json` or `--csv` can be added. Duplicate selectors, combined output flags,
benchmark settings, `--confirm-writes`, and `--require-complete` are rejected.
Use `--help` alone for general usage. Health dispatch occurs before benchmark parsing
and cannot fall back to the benchmark runner.

Drive selection resolves volume extents to unique physical disk numbers. It does
not restrict health counters to that partition. All-disk selection enumerates the
Windows DOS device namespace for PhysicalDrive names, deduplicates and sorts numbers,
and is bounded to 16 disks. Enumeration truncation is explicit. Each opened device
must return the requested disk number and FILE_DEVICE_DISK type. PartitionNumber
is recorded, not incorrectly required to be -1: whole partitionable disks can
report 0. Disk numbers can change after removal or restart.

## Reports and exit codes

Text, JSON and CSV go to stdout. JSON schema version 1 includes the selection,
`selection_state`, `selection_error`, `truncated`, `exit_code` and a `devices` array.
CSV uses the columns `disk,section,field,raw,value,unit,state,scope`.
Inspect each field's state before using its value.
See [saving reports](../README.md#saving-reports) for a PowerShell example.
Keep diagnostics on stderr separate from structured output.

Exit 0 means SMART data was obtained for every selected device, not that the devices
are healthy. Exit 6 means partial/unavailable/unsupported SMART or a truncated
selection. Optional Identify/Error Information failures remain explicit in a
successful SMART report. Exit 4 means discovery/output/allocation failure; 2 means
invalid CLI arguments. Warnings and critical assessments are data, not exit codes.
Query records include `attempted`: error codes for an unattempted query explain a
policy/capability limitation; ERROR_INVALID_DATA can also identify local response
validation, rather than a driver-returned error. Adapter fallback errors are retained.

A failure to close a health handle sets `cleanup_error` and returns exit 4,
even if SMART acquisition succeeded.

## Values and interpretation

The report includes the raw critical-warning byte, each warning bit, unrecognized
bits, composite and up to eight sensor temperatures, spare and threshold, Percentage
Used, all ten 128-bit counters, temperature-time counters, and thermal transitions/
times where defined. Identify capabilities and thresholds accompany the snapshot.

Each field carries `raw`, converted `value`, `unit`, and `state`. States distinguish
available, unavailable, unsupported, invalid, not-reported and unknown/unimplemented.
An available counter value of zero stays zero. A missing value is null in JSON or
empty in CSV, never invented as zero. Specific policies include:

- Temperature 0 means not reported; 65535 K is conservatively invalid. Other values
  convert as **C = K - 273.15**. Two decimal places express the conversion, not
  0.01-degree sensor accuracy; the source is integer Kelvin and device-defined.
- Spare/threshold values above 100 are invalid. Percentage Used retains all 0-255
  values, including values above 100; 255 denotes a saturated manufacturer estimate.
- Estimated remaining endurance is **max(0, 100 - Percentage Used)**, explicitly a
  manufacturer endurance estimate. It is not a general health score or failure probability.
- Zero Data Units Read/Written is marked not reported, as specified for the baseline
  NVMe log. Other core counters retain valid zero values. Optional sensor zero and
  thermal zero do not prove the feature was implemented.
- Thermal data is unsupported before NVMe 1.3, unknown when Identify is unavailable,
  and zero remains ambiguous between no transitions and an unimplemented field.
  Raw values are retained even when interpretation is unavailable.

### Exact 128-bit counters and data units

Four uint32 limbs decode a 128-bit little-endian counter. Division by ten uses
uint64 intermediate values for exact decimal rendering. Multiplication by 512000
uses five limbs (160 bits), because the converted value can exceed 128 bits. No
`__int128` implementation dependency exists and no counter is truncated to uint64.

**One reported Data Unit = 1000 x 512 bytes = 512,000 bytes.** The device rounds the
unit count upward. The exported `*_bytes_upper_quantized` value is the exact integer
product of the reported count and 512000, not an exact byte-accurate lifetime transfer
count. For a positive count N, the underlying counted transfer lies within the
corresponding rounded-up unit interval; metadata is excluded. Zero is not converted
into a claim that no I/O occurred.

Example boundary fixtures:

```text
2^128 - 1:
340282366920938463463374607431768211455
(2^128 - 1) * 512000:
174224571863520493293247799005065324264960000
```

All raw/converted health field values and 64-bit error counts/LBAs use decimal JSON
strings where applicable, preserving large values in JavaScript-style consumers.
Controller busy time is minutes, power-on time is hours, temperature warning/critical
time is minutes, and thermal-management total time is seconds.

### Assessment policy

Assessments are rules applied to reported fields, not a calibrated reliability model:

| Category | Rules |
| --- | --- |
| `no_reported_critical_warnings` | Valid SMART with usable basic fields and no warning rule triggered |
| `device_reported_warning` | Spare/temperature warning bits, unknown warning bits, spare below threshold, endurance estimate consumed, or historical media/data-integrity errors |
| `device_reported_critical_condition` | Reliability-degraded, media-read-only, volatile-backup-failure bits; NVMe 1.4+ PMR warning; or composite temperature meeting a valid device critical threshold |
| `unknown_or_insufficient_data` | SMART unavailable/invalid, invalid spare data, or unavailable/invalid composite temperature without stronger reported warnings |

The device's Identify temperature thresholds, when valid, provide additional
temperature warning/critical rules. Before NVMe 1.4 (or with unknown version), bit 5
is treated as unrecognized, not assumed to describe persistent memory. Unknown
future warning bits remain visible. Reasons accompany every assessment.

Nonzero general Error Information log counts **alone do not raise the assessment**.
SMART media/data-integrity errors are reported separately as historical unrecovered
errors; they do not identify individual failing NAND blocks. Unsafe shutdowns and
command errors are not automatically classified as failing media.

## Error Information log

At most the newest eight 64-byte entries are requested. ELPE is zero-based, so the
capacity is ELPE+1. If Identify is unavailable or advertises fewer than eight entries,
DiskPulse does not exceed it to satisfy Windows' 512-byte adapter-query minimum;
the error-log query is unavailable/unsupported instead.

Error count zero marks an unused/invalid entry, distinct from a valid entry whose
LBA is zero. Nonzero entries report raw status, status code and status-code type,
namespace and raw LBA. Namespace 0/FFFFFFFF and LBA FFFFFFFFFFFFFFFF do not establish
a usable address. LBA interpretation is conservatively exposed for namespace-associated
media/data-integrity or LBA-range errors; other applicability is unknown. No namespace
capacity is queried, so an address is never represented as independently range-verified.
Status type 2 is the NVMe media/data-integrity class, not universal proof of failing NAND.

This is a bounded recent log, not a full history. Controller reset/power cycles may
remove entries even though the lifetime SMART error-entry count remains nonzero.
No clear-log/reset command is issued.

The report includes both raw ELPE and the decoded capacity, plus SQID,
command ID and parameter-error location (65535 means unavailable). ELPE 0
means one supported entry and 255 means 256. Known NVMe status values include
Generic Command Status 0x02, **Invalid Field in Command**. Unknown codes stay
unknown. These fields cannot identify an issuing process. Windows controls the
wire NSID and may issue other commands. See the [error-log investigation](audits/phase-7.1.md#nvme-error-log-investigation).

## ATA/SATA, drivers, privacy, and limitations

ATA/SATA/HDD/USB/RAID buses are detected through normal device metadata. Their health
backend is unsupported. No SMART attribute/threshold layout,
vendor raw meaning, SAT bridge command or privileged pass-through is guessed.
The generic field/query-status interface can support a future separately reviewed
read-only backend. Hidden NVMe behind a bridge/RAID abstraction may also be unsupported.

Protocol queries depend on Windows/driver support, may block in a driver, and are
not guaranteed available merely because a disk is NVMe. A successful SMART query
does not imply Identify/error-log support. Only zero-access opens are attempted.
All-disk enumeration uses a bounded 32768-wide-character buffer and may fail or
truncate; it does not brute-force arbitrary device numbers.

Identify Controller necessarily returns a serial-number field in its raw response.
DiskPulse neither extracts nor exports it and clears the temporary Identify buffer.
Exports whitelist model, firmware, disk number, selected drive, scope and diagnostic
fields; no usernames, arbitrary environment values, file paths or credentials are
included. No raw Identify response is saved. CSV quotes fields and protects risky
text prefixes while leaving generated negative decimal temperatures numeric.

## Read-only operation allowlist

Raw device/volume handles request **desired access 0**, sharing read/write, with
OPEN_EXISTING. There is no GENERIC_READ/GENERIC_WRITE retry and no elevation.
Allowed operations are:

- IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS: selected-volume disk discovery.
- IOCTL_STORAGE_GET_DEVICE_NUMBER: identity verification.
- IOCTL_STORAGE_QUERY_PROPERTY / StorageDeviceProperty: model, firmware, bus.
- The same property IOCTL with NVMe protocol-specific **Identify Controller**, CNS 1.
- NVMe SMART / Health log **0x02**, 512 bytes.
- NVMe Error Information log **0x01**, first 512 bytes / eight entries, only when
  valid Identify ELPE advertises at least eight entries.

Identify and Error Information use StorageAdapterProtocolSpecificProperty. SMART
tries that controller query first; a documented StorageDeviceProtocolSpecificProperty
retry can be attempted only after ERROR_NOT_SUPPORTED or ERROR_INVALID_FUNCTION,
and only when valid Identify advertises namespace SMART support. Missing Identify,
unadvertised namespace support, command/access/I/O errors and malformed responses
do not trigger a scope retry. The same handle and access rights are used.
The report retains the adapter error and labels the successful scope. Device-query
scope is Windows-selected device/namespace scope, not falsely asserted to be global.
Error Information entries are controller-wide. A Windows physical-drive object can
represent an NVMe namespace; multiple targets can consequently report one controller.

Log queries set ProtocolDataRequestSubValue4 bit 0 to request **Retain Asynchronous
Event**. The application does not request event acknowledgement/log clearing and
does not retry with that flag disabled. A driver may reject or limit this interface.
The OS/firmware may still record a query, wake a device, or update counters; this is
not an explicit configuration-changing command.

There is no generic protocol pass-through, vendor command, Get/Set Features,
firmware operation, Format, Sanitize, Secure Erase, SMART enable/disable, self-test,
surface read, or raw disk write. Access denied and unsupported responses are reported,
never used as a reason to acquire additional permissions.

## ABI and parser validation

The MinGW build uses the SDK definitions in `winioctl.h` and `nvme.h`. `include/nvme_compat.h` verifies them at build
time instead of assuming an SDK version or compiler packing:

| ABI property | Required value |
| --- | ---: |
| DWORD and protocol/property enum width | 4 bytes |
| STORAGE_PROTOCOL_SPECIFIC_DATA size / alignment | 40 / 4 bytes |
| STORAGE_PROTOCOL_DATA_DESCRIPTOR size / alignment | 48 / 4 bytes |
| Query AdditionalParameters / descriptor ProtocolSpecificData offset | 8 bytes |
| ProtocolDataOffset / ProtocolDataLength offsets inside protocol data | 16 / 20 bytes |
| ProtocolDataRequestSubValue4 offset | 36 bytes |
| Adapter/device protocol property IDs | 49 / 50 |
| ProtocolTypeNvme / Identify / LogPage data types | 3 / 1 / 2 |
| Identify / SMART / error-entry wire size | 4096 / 512 / 64 bytes |

Additional assertions check Identify VER/ELPE/WCTEMP/HCTMA and SMART counter/sensor
offsets. The SDK's older SMART structure labels the thermal region reserved; the
byte parser uses the NVMe 1.3d-defined offsets 216-231, not invented bitfields.
An older/incompatible SDK fails compilation rather than silently changing the ABI.

Responses are untrusted. Byte counts must fit the supplied buffer. Descriptor
Version and Size must match the documented 48-byte Windows query form; protocol,
data type, log/CNS identifier, minimum/aligned offset and exact requested length
are checked. Offset+length is validated by subtraction before pointer arithmetic.
Headers are copied into aligned locals; wire fields use explicit little-endian
byte reads. Truncated, oversized, mismatched and malformed responses are rejected.
All-zero/all-FF SMART payloads are conservatively invalid, not a healthy result.
Model/firmware text is bounded and sanitized.

## Authoritative implementation references

- [Microsoft: Working with NVMe drives](https://learn.microsoft.com/en-us/windows/win32/fileio/working-with-nvme-devices) — property-query mechanism, scopes, minimum log length and retain-event mapping.
- [STORAGE_PROTOCOL_SPECIFIC_DATA](https://learn.microsoft.com/en-us/windows/win32/api/winioctl/ns-winioctl-storage_protocol_specific_data) and [descriptor](https://learn.microsoft.com/en-us/windows/win32/api/winioctl/ns-winioctl-storage_protocol_data_descriptor) — Windows ABI.
- [NVME_HEALTH_INFO_LOG](https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log), [Identify Controller](https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_identify_controller_data), and [Error Information](https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_error_info_log) — Windows structure references.
- [NVM Express 1.3d](https://nvmexpress.org/wp-content/uploads/NVM-Express-1_3d-2019.03.20-Ratified.pdf), sections 5.14.1.1/5.14.1.2 and Identify Controller — baseline wire semantics, counter units, optional fields and ELPE.
- [NVM Express 1.4c](https://nvmexpress.org/wp-content/uploads/NVM-Express-1_4c-2021.06.28-Ratified.pdf), SMART/Health — PMR warning-bit extension.
- [STORAGE_DEVICE_NUMBER](https://learn.microsoft.com/en-us/windows/win32/api/winioctl/ns-winioctl-storage_device_number) — identity fields and partition-number semantics.

No CrystalDiskInfo or third-party implementation code was copied. The ABI was
checked against the documentation and installed headers; parsers and formatting
were implemented independently.
