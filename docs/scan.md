# Read-only logical scans

[Documentation](README.md) · [Raw access policy](../SECURITY.md#raw-device-access)

`--scan` reads a selected disk or volume sequentially at queue depth 1 (QD1).
It measures latency and reports which bytes in the requested range were
successfully read. It creates no test file and issues no storage data writes.

**Only native NVMe is supported.** A volume must resolve to one disk extent.
Windows can deny raw reads even when the same drive responds to health queries.
DiskPulse reports the access error and stops. It does not elevate or switch targets.

## Check a small range

From the repository root after [building](building.md), identify your target.
Drive letters and disk numbers can change. Check the model and current mapping
before continuing.

```powershell
$exe = '.\build\mingw-release\diskpulse.exe'
$drive = Read-Host 'Drive letter to inspect'
& $exe --health --drive $drive
```

To read the **first 64 MiB of that volume** at a nominal 32 MiB/s limit, run
the following only after confirming the selection. The program prints the
scope, disk number, model, capacity, sectors and range to stderr before reading.

```powershell
& $exe --scan --drive $drive --offset 0 --length 64M --block-size 1M --rate-limit 32M --confirm-scan
```

For a physical disk, replace `--drive $drive` with `--disk N` using the verified
numeric disk number. Offset zero then starts at the beginning of the disk. A
volume's extent can start well into the device. `--full` covers the selected
scope, so a full volume scan can cover only part of a disk.

Add `--json` or `--csv` to export a report. Save the exit code immediately.
Even a failed or partial scan can produce a diagnostic report. See
[saving reports](../README.md#saving-reports).

## CLI contract

Exactly one `--disk N` or `--drive LETTER` is required. There is no all-disks scan.
Exactly one explicit range (`--length`, optional `--offset`) or `--full` is required.
There is no default scan range. `--full` means the complete capacity of the selected
scope and conflicts with both `--offset` and `--length`; it is not recommended as
the initial verification. `--confirm-scan` is mandatory before opening a raw handle.

| Option | Default / limits |
| --- | --- |
| `--disk N` | 0..65535; OS PhysicalDrive number |
| `--drive LETTER` | Local native drive letter; accepts a single letter, optionally followed by `:` or `:\` |
| `--offset SIZE` | 0; logical-sector aligned |
| `--length SIZE` | Required unless `--full`; positive, within verified capacity |
| `--block-size SIZE` | 1 MiB; power of two, 512 bytes..16 MiB; at least logical sector |
| `--rate-limit SIZE` | Omitted = unlimited; 1 MiB/s..64 GiB/s |
| `--slow-ms N` | 100; strict greater-than threshold, integer 1..60000 ms |
| `--histogram-ms A,B,...` | 1,10,100,1000; at most 16 strictly increasing integer bounds, 1..60000 |
| `--retries N` | 0; at most 2 retries per region |
| `--subdivide` | Off; recursively split eligible failures on sector boundaries |
| `--max-extra-requests N` | 256; 0..4096 total retry and subdivision requests per scan |
| `--max-consecutive-errors N` | 16; 1..1024 consecutive failed initial block reads; recovery does not reset |
| `--temperature-limit C` | Omitted = disabled; integer 30..85 Celsius, explicitly enables monitoring |
| `--temperature-interval S` | 10; integer 1..300 seconds; requires a temperature limit |
| `--no-health` | Disables before/after snapshots, not explicitly enabled monitoring |
| `--json` / `--csv` | Mutually exclusive; default text |

Size suffixes follow the existing binary parser: `M` and `MB` both mean MiB;
plain integers mean bytes. Offsets/capacity are 64-bit, bounded by INT64_MAX for
Win32 signed seeks. Unknown/duplicate/incompatible arguments are rejected.
Benchmark options, `--health`, `--all-disks`, queue depth, thread count and write
confirmation cannot be mixed into scan mode.

## Rate limiting

Rate pacing counts every attempted request, including failures, retries and subdivisions.
Each request is prepaid: admission time must be at least the preceding actual
admission time plus `ceil(request_bytes * QPC_frequency / bytes_per_second)` ticks;
the first request uses scan start as its predecessor. The final request is prepaid
too. Long reads/polls can cover the next request's interval but do not accumulate
credit for a multi-request catch-up burst. Thus admitted bytes since start are
bounded by rate * elapsed QPC time; an arbitrary shorter window has at most one
configured block of boundary burst. This bounds logical request admission, not
instantaneous controller transfer speed. QPC tick and Sleep rounding may reduce
achieved throughput, particularly for small blocks. Waits are at most 50 ms per
iteration and check cancellation/temperature. Unrepresentable deadlines fail safely.

Some block sizes and rates can yield sustained throughput around half the
configured cap. The cause remains open. See the [hardware observations](development-history.md#phase-73).

## Temperature monitoring

Temperature monitoring is explicitly enabled with `--temperature-limit`, an integer
30..85 Celsius. `--temperature-interval` is 1..300 seconds, default 10, and is rejected
without a limit. These input bounds are application policy, not manufacturer operating
limits. Monitoring polls before the first data read, then when due between requests,
during pacing waits, and after the final read if due. The interval begins when the
previous poll completes. `--no-health` disables the before/after snapshots; an
explicit temperature limit still enables monitoring.

Each poll opens only the verified physical disk with access 0 and OPEN_EXISTING,
checks its number and NVMe model/firmware against the scan target, queries controller
SMART log 0x02 once, rechecks the number, and checks handle closure. The raw handle's
identity/capacity/volume mapping are rechecked around this query. Polls do not request
Identify or Error Information logs, perform a namespace retry, or change controller
thermal settings. Missing/invalid temperature, denied/unsupported queries, identity
mismatch or cleanup failure stops as `temperature_unavailable` (exit 4). No further
raw data read is issued after a failed check.

Reaching or exceeding the limit stops as `thermal_stop` (exit 6), with Windows error
0 and no invented media error. Integer Kelvin is converted using K-273.15: at a
65 C limit, 338 K (64.85 C) is below it and 339 K (65.85 C) reaches it. Poll counts,
last/raw/max temperature, elapsed poll timestamp, query errors and identity status
are exported. Sensor precision/staleness is device-controlled. A blocked synchronous
read, query or output operation, or OS scheduling, can delay checks; this is not a
hard real-time thermal guarantee. A due final poll can report a thermal stop even
when the requested bytes have already been read completely.

For example, append `--temperature-limit 65 --temperature-interval 10` to
the range check to enable polling. Polls can wake the device, affect command
counters and add overhead.

## Measurement and coverage

Latency spans the synchronous positioning/read callback, timed by QPC. It includes
OS/driver wait and scheduling delay. Setup, before/after SMART snapshots and final
handle closure are outside scan elapsed time. Scan-time temperature polls are included
in elapsed time but excluded from read latency. Pacing, progress and buffer scrubbing between reads
are inside elapsed time but outside individual read latency. The final display
and serialization are outside the measured interval. No warm-up is performed.

- `bytes_attempted`: all requested bytes, including failed, retry and subdivision requests.
- `bytes_transferred`: valid Win32-reported bytes, including repeats and partial reads.
- `bytes_successfully_read`: unique bytes verified by complete, successfully timed reads.
- `unreadable_bytes`: terminal logical read-failure regions; not a diagnosis of physical NAND.
- `unverified_bytes`: attempted regions without a complete verified read, for other reasons.
- `unscanned_bytes`: requested bytes not reached/attempted.
- `coverage_percent`: unique successfully read bytes / requested range length.
- `processed_percent`: (read + unreadable + unverified) / requested range length.
- `target_read_percent`: unique successfully read bytes / selected disk or volume capacity.

Unique category counts never include parent-and-child or retry duplicates. A
partial request conservatively leaves its entire region unverified unless a
later complete retry/subdivision succeeds. Throughput uses unique verified bytes
divided by elapsed seconds, then 1,000,000 for MB/s or 1,048,576 for MiB/s.

### Latency distribution

All validly timed attempts, including errors/retries, enter latency statistics.
Minimum/maximum and sample count are exact QPC observations. Mean uses compensated
floating-point summation. The bounded percentile histogram has 4,097 bins: zero
plus 64 subdivisions per binary octave across uint64 ticks. Rank is nearest-rank
`ceil(p * N)`, with a minimum rank of one. Reported percentiles are the selected
bin's inclusive upper tick, capped at the observed maximum. Integer ticks below
128 are exact; larger bins have at most 1/64 (1.5625%) relative width, plus QPC
quantization. These are clearly labelled upper estimates, not exact sorted samples.
Example ticks 1000,1100,1200,1300: sum 4600, mean 1150, P50 upper 1103, P95 upper 1300.

Display histogram buckets are mutually exclusive: first <= bound, then greater
than the previous bound and <= current bound, then an overflow bucket. They are
independent of the percentile histogram. Fixed counts use strict `>` 1/10/100/1000
ms. Slow records use `--slow-ms` and include offset, size, elapsed completion
timestamp, latency and Windows error. The UTC start anchor supports approximate
correlation with Windows storage events; it does not establish causality or precise
cross-clock synchronization.

## Errors and recovery

The default consecutive-initial-error limit is **16**, configurable from 1 to 1024
with `--max-consecutive-errors`. Only the first read of each top-level sequential
block changes the streak: a complete success resets it; an error or partial read
increments it. Successful retries and subdivisions do not reset it. On the Nth
consecutive initial failure, that block is classified, no recovery request for it
is submitted, and subsequent blocks stay unscanned. Existing error events, unique
coverage and retry counts remain intact. The status is `consecutive_error_limit`,
exit 6. Fatal access/removal/parameter errors still stop immediately. A blocked
individual driver call is not bounded by this count.

CRC/read-fault/sector-not-found errors identify logical read failures, not a NAND
defect. Generic I/O-device errors/timeouts are unverified and may be path/controller
failures. Access errors, invalid parameters/responses, unsupported operations and
removal are separate classifications that stop the scan. Partial success is distinct
from a Windows error. Recoverable failures optionally retry and then subdivide;
the global extra-request cap applies to both, including nested children.
No repair/remap action occurs. There are no retries by default.

### Memory and cancellation

Error events, slow events and final failed ranges each retain the first 256 records
and count subsequent drops. A sector-aligned map has at most 256 contiguous regions
with exact category byte counts, plus slow observations. The display state is a
summary; mixed bins must be interpreted using their counts. A slow request can
overlap several map regions, so per-region slow observations must not be summed as
the global number of slow requests. Full coverage/map totals survive event truncation.
The read buffer is at most 16 MiB plus alignment padding, histogram size is fixed,
and serialization is capped at 1 MiB. Memory does not grow with device capacity.

One worker owns all QD1 I/O. The main thread handles cancellation by setting a token
and repeatedly requesting CancelSynchronousIo on that worker, then joins it. This
is a control thread, not parallel scanning. Returned success can win a cancellation
race and is accounted for; no handle/buffer is freed while a read is outstanding.
Cancellation is checked before raw open and before each read/pacing sleep. A blocked
driver request can delay Ctrl+C indefinitely; forced thread termination is not used.
Closing/killing the process may prevent a final report; Windows reclaims handles.
No temporary benchmark file or application data write needs cleanup in scan mode.

## Exit codes

| Exit | Meaning in scan mode |
| --- | --- |
| 0 | Requested range completely verified; inspect any recovered errors |
| 2 | Invalid or incompatible CLI arguments |
| 3 | Unsupported interface, geometry or topology |
| 4 | Setup/access/I/O/clock/output/identity/close failure, or enabled temperature monitoring unavailable |
| 5 | Missing explicit `--confirm-scan`; no raw handle opened |
| 6 | Partial coverage, thermal stop, or consecutive-initial-error limit; inspect status |
| 130 | Cancelled after the active synchronous call returned |

An output failure returns 4 even if the read loop completed. Access denial is a
failure, not an unreadable-media finding. Missing optional SMART data does not by
itself invalidate successfully read bytes. Exit 0 certifies neither data correctness
nor physical media health; recovered attempt errors remain in the report.

## Target identity and failed opens

Reports separate a requested disk from an identity verified through an open
handle. For example, if Windows denies a disk open with error 5, the
following fields explain where the operation stopped.

| Field | Meaning on a denied request for disk N |
| --- | --- |
| requested target / requested_disk_number | disk N / its decimal string |
| attempted_device_path | `\\.\PhysicalDriveN` |
| resolved_disk_number | unknown / JSON null / empty CSV value |
| verified_disk_number | unknown / JSON null / empty CSV value |
| identity_verification_state | unresolved |
| handle_cleanup_state | no_handle_opened |
| handles_opened / handle_close_successes | 0 / 0 |
| cleanup_windows_error | 0 (distinct from the open error 5) |

Resolved observations do not automatically become verified identity. Verification
query failures and mismatches are explicit states; geometry/topology/range readiness
is separate (`read_gates_passed_before`, with `verified_before` retained as an alias).
A volume whose resolution fails has no attempted path or disk number.
The compatibility `disk_number` key aliases `verified_disk_number` and can be null.

Cleanup states are `no_handle_opened`, `all_opened_handles_closed`, `cleanup_failed`
and `unknown`. The legacy `handles_closed` JSON/CSV field is null/empty for no-open
or unknown, true for all closed, false for failed cleanup. Counts/errors refer to
the raw scan handle; health/console handle errors are separately propagated. A
partial-initialization failure closes the acquired handle and records its outcome.
If CloseHandle fails, exit 4 is reported without claiming closure or blindly retrying
a potentially reused handle. The original setup error and cleanup error stay separate.

## SMART and outputs

Existing access-0 health queries collect before/after Critical Warning, Composite
Temperature, media/data integrity errors, general Error Information Log entry count,
Available Spare, Percentage Used, Data Units Read and Data Units Written. Values, availability, errors and protocol
property/scope are preserved. Counters remain exact decimal strings. Comparison is
suppressed if model, firmware, scope or final target verification differs. Counter
decreases may indicate reset; changes can be caused by unrelated activity or the
diagnostic queries. No logs/counters are cleared. Cancellation skips the after query;
`--no-health` disables both snapshots, independently of opt-in temperature monitoring.
Data-unit counts retain exact 128-bit decimal strings and their 512,000-byte quantized
unit. Comparison never narrows to uint64, subtracts or infers scan-only traffic.
Decreases are labelled possible reset, maximum unchanged counters flag possible
saturation, unavailable fields are not compared, and malformed/out-of-range decimal
values are rejected for comparison. A blocked health query can also delay termination.

See [NVMe error information](health.md#error-information-log) for controller
status fields and limits on attribution.

JSON includes the target, parameters, totals, latency, histogram, events, map,
health comparisons, status, errors and limitations. All 64-bit integers are decimal
strings; percentages/times are numbers or null when unavailable. CSV is a long-form
`section,index,field,value,unit` table containing the same data. No serial number,
sector payload, username or unrelated environment information is exported.

## Raw-access boundary and target verification

`src/scan_device.c` owns the raw HANDLE privately. Its only open is
`GENERIC_READ`, `OPEN_EXISTING`, `FILE_FLAG_NO_BUFFERING`, with read/write sharing.
It exposes a read-only callback, clock, cancellation and close interface, not a
general raw HANDLE to the engine. The engine calls SetFilePointerEx/ReadFile at
QD1. There is no WriteFile/WriteFileEx, generic pass-through, lock, dismount,
repair, remap, format, erase, sanitize or configuration-changing control request
in the raw module. Sharing write access allows normal Windows activity; it does
not grant DiskPulse write permission.

The scan query allowlist is device number, length, access alignment, device
descriptor and (for volumes) disk extents. Returned lengths, descriptor layouts,
sector powers/alignment, signed capacities and subtraction-based range bounds
are validated. The actual handle must identify FILE_DEVICE_DISK and the requested
disk number. Volume selection resolves a native local drive to a volume GUID,
rejects substituted/custom mappings, and requires exactly one matching physical
extent. There is no fallback from a volume to a larger physical disk.

The only allowed bus is **BusTypeNvme**, with a direct-access device descriptor.
USB (including USB-to-NVMe bridges), SATA, ATA, SAS, SCSI, SD, MMC, UFS, RAID,
virtual, Storage Spaces, network and unknown buses are rejected. Missing bus
metadata or geometry fails closed. Windows/driver reporting is trusted; this
cannot disprove a malicious driver or virtualization hidden behind BusTypeNvme.

Identity, capacity, volume mapping and extent are rechecked before and after the
read loop. A stable handle prevents normal path replacement from redirecting
subsequent reads, but there is no protection against a malicious kernel/driver or
administrator. Same-number, same-capacity hardware replacement is not cryptographically
identified; no device serial is exported. Device removal and failed verification
are visible failures. No existing filesystem file is opened by the scan engine.

Buffers use VirtualAlloc with physical-sector-aligned addresses; lengths and
offsets are logical-sector aligned. A final request can be shorter than the chosen
block size. There is no buffered fallback and no read beyond the verified capacity
or the independently enforced authorized interval. Full scans authorize `[0,capacity)`;
bounded scans authorize only the requested offset and length. Checks use subtraction
to prevent overflow and reject before SetFilePointerEx as well as ReadFile.
Filesystem drivers can still reject a volume's tail. DiskPulse deliberately does
**not** issue FSCTL_ALLOW_EXTENDED_DASD_IO or any other boundary bypass; rejected
regions remain unverified. Whole-disk and mounted-volume behavior may differ.

Raw contents are not interpreted, retained in results or exported. The buffer is
cleared with SecureZeroMemory after each returned read and before VirtualFree.
Temporary process memory, OS paging, crash dumps and kernel buffers are outside
the report-privacy guarantee.

## Interpretation and limitations

**A successful logical scan is not proof that every physical NAND cell is healthy.**
SSDs expose translated logical addresses. TRIM, unwritten regions, controller
caches, spare blocks, wear levelling and the FTL can prevent a read from touching
particular physical cells. Data can also be readable but incorrect; scan mode has
no known-data comparison. Use [file verification](integrity.md) for that check.
A scan can heat the device and compete with live filesystem activity.
DiskPulse does not lock or snapshot a volume.

## Implementation references

The [scan](audits/phase-7.md), [identity and cleanup](audits/phase-7.1.md)
and [range and pacing](audits/phase-7.2.md) records document the implementation
reviews. Automated scan tests substitute device calls.

- [File buffering and alignment](https://learn.microsoft.com/windows/win32/fileio/file-buffering)
- [Device/volume length](https://learn.microsoft.com/windows/win32/api/winioctl/ni-winioctl-ioctl_disk_get_length_info)
- [Storage alignment descriptor](https://learn.microsoft.com/windows/win32/api/winioctl/ns-winioctl-storage_access_alignment_descriptor)
- [Device descriptor](https://learn.microsoft.com/windows/win32/api/winioctl/ns-winioctl-storage_device_descriptor)
- [Storage bus types](https://learn.microsoft.com/windows/win32/api/winioctl/ne-winioctl-storage_bus_type)
- [Cancellation limitations](https://learn.microsoft.com/windows/win32/fileio/canceling-pending-i-o-operations)
- [NVMe generic status codes](https://learn.microsoft.com/windows/win32/api/nvme/ne-nvme-nvme_status_generic_command_codes)
- [NVMe media status codes](https://learn.microsoft.com/windows/win32/api/nvme/ne-nvme-nvme_status_media_error_codes)
