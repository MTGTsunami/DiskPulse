# Phase 7.1 corrective audit - December 2, 2026

[Audit index](README.md) · [Development history](../development-history.md)

> Historical record for Phase 7.1. File names, line numbers, build paths and validation
> results refer to the reviewed snapshot. See the [current guides](../README.md) for usage.

Version `0.7.1-phase7.1` addresses the owner's non-elevated `--disk 1` scan failure
and audits the query/lifetime paths before any elevated testing. The owner observed
ERROR_ACCESS_DENIED with zero requests, but the Phase 7 report displayed disk 0 and
`handles closed: no`. No real raw-device scan or live NVMe query was performed during
this corrective audit. The evidence below distinguishes observed behavior, source
and mock evidence, and unresolved driver-level attribution.

## Root causes and fixes

| Finding / severity | Root cause and impact | Remediation |
| --- | --- | --- |
| S71-01 medium: unresolved identity printed as disk 0 | `scan_device.c:dp_scan_device_open` zeroed the target; disk was assigned only after successful number/length queries. `scan_report.c` printed that field unconditionally after an open failure. This could mislead a subsequent target decision. | Keep requested options separate; record attempted-open path, whether a number was resolved/verified, and an explicit verification state. JSON unknowns are null, CSV unknown values empty, text unknowns labelled. No unresolved default becomes disk 0. |
| S71-02 medium: ambiguous cleanup and ignored close errors | One false Boolean covered no successful open, unattempted cleanup and close failure. The failed-initialization path ignored CloseHandle's result. | A persistent raw-handle ledger records no handle opened / all opened handles closed / cleanup failed / unknown, open/close counts, and a separate close error. Early failures use the same close routine; the original setup error remains available. No retry against a possibly reused handle. |
| S71-03 medium: namespace SMART retry without capability gating | Controller-query failure could trigger a device/namespace query even without advertised per-namespace SMART support, and after non-interface errors. This could issue an unsupported command on some devices. | Same-handle namespace retry requires valid Identify with namespace SMART capability plus ERROR_NOT_SUPPORTED or ERROR_INVALID_FUNCTION. No retry after access denial, invalid parameters, malformed response or other I/O error. No RAE downgrade or target change. |
| S71-04 low: metadata/health close failures hidden | Query-only health and metadata paths attempted CloseHandle but discarded failure. | Health exposes cleanup_error and exits 4 on failure. Metadata becomes unavailable with the close error; volume discovery stops. Synthetic close failures cover these paths. Scan control-thread close failure also returns 4. |
| S71-05 low: ELPE presentation ambiguous | The decoder already added one correctly, but only the decoded `error capacity` was shown. | Preserve/export `elpe_raw` and `supported_error_log_entries`; retain `error_log_capacity` as a decoded-count compatibility alias. Boundary tests cover 0/62/63/255 -> 1/63/64/256. |

No evidence of alternate-disk fallback was found. This conclusion comes from the
complete control-flow trace and substituted-call tests, not from assuming the
original display was cosmetic. No known critical issue was found in this focused
review; this is not a general security certification.

## Target trace and failure contract

1. `src/main.c:11` dispatches scan mode before health/benchmark code.
2. `src/scan_cli.c:33`, disk option at line 56, validates the integer and stores 1
   in `options.disk`; the caller never substitutes the working-directory drive.
3. `src/scan_run.c:135` requires confirmation; `scan_worker` calls the native open
   at line 73. `src/scan_device.c:99` formats the numeric PhysicalDrive path from
   those options. A volume selector follows a separate GUID-resolution branch.
4. The sole scan CreateFileW at `src/scan_device.c:136` attempts PhysicalDrive1 once.
   If denied, the function performs no metadata query and no ReadFile, records no
   successfully opened handle, frees its context and returns the error. No retry,
   enumeration, fallback target or elevation exists.
5. After a successful open, the number query records the resolved number even if a
   later length query fails. A requested/observed mismatch rejects the target.
   Extents, geometry, capacity/range and allowed bus metadata must pass before
   `native_reader.ready` becomes true. A failed re-verification clears that gate.
6. `src/scan_report.c:163` and `:312` serialize/print the separate states. A resolved
   mismatch can show requested 1, resolved 99, verified null, state mismatch; it
   cannot relabel 99 as the requested or verified target. Geometry/topology readiness
   (`read_gates_passed_before`, compatibility alias `verified_before`) remains
   distinct from verified disk-number identity.

The denied-open fixture traverses the real parser, native scan module, worker and
renderers with substituted Win32 functions. Its corrected text includes:

```text
Requested target: disk 1
Attempted device path: \\.\PhysicalDrive1
Resolved disk number: unknown
Verified disk number: unknown
Identity verification state: unresolved
Raw scan writes: 0; benchmark files: 0; raw handle cleanup: no_handle_opened (opened 0, closed 0, Windows error 0)
```

`target.path` remains the constructed path, if available;
`target.attempted_device_path` is null unless an open was actually attempted.
`requested_disk_number` is null for drive selection. `resolved_disk_number` is an
observation, not proof of matching the request. `verified_disk_number` is present
only after identity verification. The old `disk_number` key now aliases the verified
number and can be null. `handles_closed` is null for no-open/unknown, true for all
closed, false for cleanup failure. Automation should use `handle_cleanup_state`,
counts and `cleanup_windows_error`; this ledger covers the raw scan handle, not
health/console handles. Failures of those other handles are separately propagated.

An access-denied open returns exit 4 with Windows error 5 and no handle leak because
no handle was acquired. Partial initialization closes the one acquired handle.
Close failure records exit 4 and does not falsely claim closure; Windows process
teardown remains the eventual resource boundary if CloseHandle fails. The scanner
never releases a buffer while a synchronous read is outstanding.

## Raw-access call-site inventory (final 0.7.1 sources)

Line numbers refer to the source manifest in `build/phase71-evidence/`.

| Source / function / line | Access or operation | Guard / lifetime |
| --- | --- | --- |
| `src/scan_device.c`, `dp_scan_device_open`, 136 | CreateFileW: GENERIC_READ, OPEN_EXISTING, NO_BUFFERING | Exact numeric disk path or resolved volume GUID; one attempt; explicit confirmation |
| `src/scan_device.c`, `native_read`, 41 | ReadFile; SetFilePointerEx at 40 | Private handle, readiness gate at 33, sector/buffer/capacity bounds; readiness set only at 198 |
| `src/scan_device.c`, `query_number`, 64 | IOCTL_STORAGE_GET_DEVICE_NUMBER | Length/type checked; requested disk matched |
| `src/scan_device.c`, `query_length`, 74 | IOCTL_DISK_GET_LENGTH_INFO | Positive signed-64 capacity; no overflow/beyond-capacity reads |
| `src/scan_device.c`, `query_extent`, 85 | IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS | Exactly one matching extent; no physical fallback |
| `src/scan_device.c`, `dp_scan_device_open`, 154 / 182 | IOCTL_STORAGE_QUERY_PROPERTY: access alignment / device descriptor | Strict returned bounds and supported geometry/local bus; no generic IOCTL input |
| `src/scan_device.c`, `dp_scan_device_verify`, 208 | Repeats number/length/mapping/extent verification | Before reads and after loop; failure disables native read gate |
| `src/scan_device.c`, `dp_scan_device_close`, 242 | CloseHandle | Records outcome on normal and failed initialization; no blind second close |
| `src/health_io.c`, `query_device`, 55 | CreateFileW: access 0, OPEN_EXISTING | Selected PhysicalDrive only; no rights retry |
| `src/health_io.c`, `query_device`, 60 / 75 | Device number / StorageDeviceProperty | Metadata-only; reject wrong number before protocol queries |
| `src/health_io.c`, `protocol_query`, 27 | IOCTL_STORAGE_QUERY_PROPERTY | Only the three operations built by `health_parse.c:63`; close checked at 136 |
| `src/disk_info.c`, `query_physical`, 105 / 111 / 115 | Access-0 OPEN_EXISTING / StorageDeviceProperty / checked close | Query-only metadata; close failure marks metadata unavailable |
| `src/disk_info.c`, `dp_disk_info_query_volume`, 144 / 148 / 152 | Access-0 OPEN_EXISTING / volume extents / checked close | No data reads/writes; close failure stops discovery |
| `src/io_engine.c`, owned-file creation, 383 | Read/write/DELETE, CREATE_NEW | Benchmark file only, exclusive owned path and verified volume; not a raw handle |
| `src/io_engine.c`, write call at 472; `src/io_async.c`, write call at 133 | WriteFile on `session->file` | Benchmark ownership/budget gates; neither accepts the private scan handle |

All production CreateFileW, ReadFile, WriteFile and DeviceIoControl sites were
searched and their handle provenance reviewed. There is no raw WriteFile/WriteFileEx,
write-capable raw open, modifying storage IOCTL, pass-through, lock/dismount,
privilege/elevation command or new application process/network path. Existing
test harness subprocesses are separate from the production executable. The
health same-handle scope retry is not an alternate-device fallback.

## NVMe error-log investigation

The supplied snapshot reports Error Information Log Entries 768, media integrity
errors 0 and latest status 0x4004 (SCT 0 / SC 0x02). The earlier total was 760.
Those observations do **not** identify the issuer of the eight intervening events.
The shown successful SMART query used property 49 with adapter error 0, so the
namespace retry corrected above was not exercised by that shown query. No claim
is made that DiskPulse caused, or could not cause, other controller command errors.

The native request builder was reviewed against Microsoft's
[NVMe query guide](https://learn.microsoft.com/windows/win32/fileio/working-with-nvme-devices),
[protocol type mapping](https://learn.microsoft.com/windows-hardware/drivers/ddi/ntddstor/ne-ntddstor-_storage_protocol_nvme_data_type),
and [Get Log Page subvalue union](https://learn.microsoft.com/windows-hardware/drivers/ddi/ntddstor/ns-ntddstor-storage_protocol_data_subvalue_get_log_page).
Input protocol data is zero-initialized; the payload offset is 40 bytes from the
protocol structure (48 from the buffer start), not a device LBA/log offset.

| Operation | Property / data type | Request value | Payload / total buffer | Other input fields |
| --- | --- | ---: | --- | --- |
| Identify Controller | 49 / Identify | CNS 1 | 4096 / 4144 bytes | Subvalues and FixedProtocolReturnData zero |
| SMART | 49 / LogPage; optionally 50 under the new capability gate | LID 0x02 | 512 / 560 bytes | Log offset low/high 0; LSI 0; subvalue4=1 |
| Error Information | 49 / LogPage | LID 0x01 | 512 / 560 bytes | Same zero offset/LSI and subvalue4=1; requires decoded ELPE capacity >=8 |

RAE is Windows subvalue4 bit 0 (not command CDW10 bit 15); other bits remain zero.
An installed-header bitfield test confirms this encoding. Log queries do not put a
namespace ID into the log-offset field. Windows selects the wire NSID from the
property/handle; DiskPulse does not observe the final command sent by the driver.
The new namespace retry gate is therefore conservative, not proof of driver behavior.

[NVMe 1.3d](https://nvmexpress.org/wp-content/uploads/NVM-Express-1_3d-2019.03.20-Ratified.pdf),
sections 5.14/5.14.1.1/5.14.1.2 and Identify Controller, defines controller-wide Error
Information, optional namespace SMART, Invalid Field responses for unsupported
command fields/scopes, and zero-based ELPE. RAE requests retention of asynchronous
events; it does not prevent a controller from recording a rejected query.
Thus query-only is not a guarantee of an unchanged error counter. Driver-generated
metadata queries, namespace mapping, compatibility, firmware or unrelated software
remain possible contributors. The supplied log has neither an issuer nor a full
command trace. Zero media integrity errors is distinct from controller command errors
and is not a complete-media-health guarantee.

ELPE decoding at byte 262 was already correct. The old displayed capacity 63 implies
raw 62 under that decoder; this is an inference from the old output, not a new device
read. New output displays both explicitly. Additional existing-log fields (SQID,
command ID and raw parameter-error location) are now retained for review; 0xFFFF
means unavailable. They do not by themselves attribute an error to a process.
There is no additional query, reset, log clearing or unsupported-command experiment.

## Regression coverage, validation and write ledger

Added `tests/test_scan_failures.c`, shared `scan_device_fixture.h` and
`metadata_fixture.h`. Extended existing scan/native/worker/report/PowerShell tests,
health parser/query/export tests and metadata tests. All 30 previous CTests remain;
the new test brings the total to 31. Tests cover:

- Exact original CLI -> PhysicalDrive1-only open; denied open has no IOCTL/read/close.
- Failed drive resolution has no open, unresolved identities stay unknown, mismatched
  number 99 cannot become verified 1, no fallback, and JSON/CSV/text agreement.
- Allocation failures before/after open, malformed number response, failed capacity,
  geometry/frequency/metadata/topology, closed/failed/unknown cleanup and no double close.
- Access-0 health/metadata call flags and close failures; capability-gated same-handle
  retry, no retry after command/access errors, exact protocol fields and RAE layout.
- ELPE 0/62/63/255 boundaries, SCT 0/SC 2 without media diagnosis, and exact prior
  benchmark/scan/health regressions including cancellation and cleanup.

Debug and Release were rebuilt cleanly with warnings as errors using the existing
CLion GCC/CMake/Ninja tools. Full CTest results and final artifact details are recorded
in the Phase 7.1 evidence directory and the ledger below. GCC static analysis was rebuilt from
scratch with no diagnostics. No tools were installed, no PATH/security settings were
changed, and no elevation was requested. Only mock/native-boundary tests were used
for the new failure scenarios; no physical media was changed to simulate errors.

Declared cumulative cap: **64 MiB / 67,108,864 benchmark bytes**, including reruns.
One complete suite per configuration is budgeted at 15,876,096 bytes, comprising
suite smoke 3,166,208; exports 2,105,344; async smoke 5,341,184; synchronous smoke
4,214,784; console cancellation 1,048,576. New tests and focused reruns write zero
benchmark bytes. Source/build/evidence files, filesystem metadata and OS/device write
amplification are excluded; the ledger is application-reported completed file data.

| Actual Phase 7.1 execution | Benchmark data written |
| --- | ---: |
| Debug full CTest, 31/31 passed | 15,876,096 bytes |
| Release full CTest, 31/31 passed | 15,876,096 bytes |
| Focused/mock regressions, static analysis and synthetic denied reports | 0 |
| **Total** | **31,752,192 bytes** |

Raw scan reads: **0**. Raw scan writes: **0**. Live health-query invocations: **0**.
The existing benchmark tests' read-only metadata queries remain permitted; these
are not actual raw-data scans or NVMe health-log experiments. Owned benchmark files
were removed with verified cleanup. No failed full-suite rerun was needed.

Current Release: **301,765 bytes**, SHA-256
`D8D11483E890353CF7C726DA38B310E29A857FBAC7F0D316433508898F85AA97`.
Direct imports are **KERNEL32.dll** and **msvcrt.dll**; PE flags retain DYNAMIC_BASE
and NX_COMPAT. An executable-only copy ran `--version` with unchanged PATH, no
adjacent DLLs and no device access. No clean Windows VM or MSVC run is claimed.
Evidence is in `build/phase71-evidence/`: build/analyzer logs, full CTest logs,
`denied.txt`, `denied.json`, `release-pe.txt`, `source-sha256.csv`, `write-ledger.json`
and `raw-access-inventory.txt`. These build artifacts are ignored by version control;
preserve them with the source for an external review.

After the full suites, a final report-only clarification named read readiness
separately from disk identity verification. Both configurations passed all 14
affected scan/health/metadata/CLI checks again; the final source passed GCC analysis.
These focused reruns added zero benchmark writes. The fingerprint above is the
final executable after that clarification.

Remaining risks: untested actual raw-driver behavior, best-effort cancellation and
driver liveness, privileged namespace/driver tampering, hidden topology, and unknown
origin of the observed NVMe error increments. A failed CloseHandle is reported but
not force-repaired or retried. External review is recommended before elevated scans;
no claim of complete security or production readiness follows from passing tests.
No Phase 8, new ATA/HDD backend or GUI work was undertaken.
