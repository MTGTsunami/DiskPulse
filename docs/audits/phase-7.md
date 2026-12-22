# Phase 7 addendum - read-only logical scan

[Audit index](README.md) · [Development history](../development-history.md)

> Historical record for Phase 7. File names, line numbers, build paths and validation
> results refer to the reviewed snapshot. See the [current guides](../README.md) for usage.

Version `0.7.0-phase7` adds a separate synchronous QD1 raw-read path. The existing
24 tests remain and six scan tests were added. Debug/Release each passed 30/30;
after final scan topology/report refinements, all 23 tests without benchmark writes
passed again in both builds. Warnings remained errors, and the installed GCC
`-fanalyzer` passed for all production sources, with the changed files reanalyzed.
No warning suppression, dependency installation, PATH change, elevation request,
real raw scan, full-device read, destructive test, Phase 8 or GUI work occurred.

## Scope and changed files

- Added `include/scan.h`, `src/scan_cli.c`, `src/scan_device.c`, `src/scan_engine.c`,
  `src/scan_run.c`, `src/scan_report.c`, and `SCAN.md`.
- Added `tests/test_scan_cli.c`, `test_scan_engine.c`, `test_scan_device.c`,
  `test_scan_report.c`, `test_scan_run.c`, `scan_fixture.h`, `test_scan_exports.ps1`.
- Updated main mode dispatch, benchmark help/version, CMake, health parser/report
  declarations and status descriptions, health ELPE fixtures, CLI/export version
  expectations, README, SECURITY and HEALTH documentation.
- Benchmark file/IOCP engines, write reservations and filesystem hardening were
  preserved and tested. No raw scan handles flow into the benchmark write engine.

## Findings and remediation

These are development-review findings for the new path, not claims of previously
exploitable shipped vulnerabilities. No known critical finding remains from this
review; that is not proof of absence.

| ID / severity | File and function | Cause / impact | Remediation and verification |
| --- | --- | --- | --- |
| S7-01 high | `scan_device.c`, `dp_scan_device_open` | Optional bus metadata could let a virtual/RAID/unknown disk be described as standalone physical coverage | Require validated direct-access descriptor and a local bus allowlist; reject unsupported/missing metadata before reads. Mocks cover RAID, Spaces, virtual, iSCSI, malformed version and unavailable metadata. |
| S7-02 medium | `scan_engine.c`, `dp_scan_percentile` | Naive upper-bound calculation could overflow at the uint64 tick ceiling | Use base + subdivision start + width minus one, with checked rank accumulation. UINT64_MAX, exact low bins and independent expected values are tested. |
| S7-03 medium | `scan_engine.c`, `region_read` / `mark` | Parent/child/retry accounting or a partial read could overstate verified coverage | Separate attempted/transferred/unique counters, classify partial region conservatively, mark leaf coverage once, detect overlaps, and cap all extra requests. Failure/recovery/subdivision/cap fixtures verify exact totals. |
| S7-04 medium | `scan_run.c`, `scan_worker`; `scan_device.c`, open/read | Cancellation races could admit a new read or free active request storage | Check token before open/read/pacing; QD1 worker owns resources; control thread requests CancelSynchronousIo and joins. Mocks cover pre-cancel, success/abort race, and console-handler token. No forced close/termination. |
| S7-05 medium | `scan_report.c`, `dp_scan_serialize` | Malformed internal map totals could underflow exported unscanned counts | Validate counts, continuity, range bounds and overflow before serializing. Corrupted-map/counter fixtures fail closed. |
| S7-06 low | `scan_report.c`, `quote` / health output | CSV formula defence could distort negative Celsius; missing field availability could imply zero | Preserve strictly numeric signed decimal values, protect other formula prefixes, and export per-field states. Negative Celsius and leading-space formula fixtures pass. |
| S7-07 informational | `health_parse.c`, Identify/status decoding | Raw status and zero-based ELPE could be misinterpreted by users | Keep raw values, add selected official NVMe status descriptions including SCT=0/SC=0x02 Invalid Field in Command; test ELPE 0->1 and 255->256. Existing eight-entry read cap remains. |

## Read-only and lifetime review

The native module's only raw open requests GENERIC_READ with OPEN_EXISTING and
FILE_FLAG_NO_BUFFERING. Its query operations are device number, length, alignment,
device descriptor and volume extents. Tests substitute the actual production
Win32 call boundary and reject any unexpected access flags, disposition, IOCTL or
property ID. There is no raw write, generic pass-through, filesystem modification,
lock, dismount, extended-DASD control, repair/remap or privilege fallback.

Verified range bounds use capacity subtraction, every request checks offset/length
and buffer alignment, and the final short sector-aligned request cannot exceed
capacity. GUID volume selection requires one matching extent; no volume-to-disk
fallback occurs. Handle identity and capacity are checked before/after the loop.
Read/write sharing does not confer write access. Substituted mappings and unsupported
topologies fail closed. Official Windows sources and scope limits are in the [scan guide](../scan.md#implementation-references).

The generic scanner has only a read callback; the raw handle is private. Its single
worker does synchronous reads and clears buffers after each returned operation.
The control thread requests cancellation and waits for return before any close/free.
QPC failure, oversized byte response, output error, fatal request error and allocation
failure stop safely. No raw data is placed in event/report structures. All arrays
are bounded; one buffer <=16 MiB plus alignment, 4,097 latency bins, three event
lists of 256 each, 256 map regions and a 1 MiB serialization limit.

## Measurement verification

Fixtures independently check 8,192 unique bytes read in 0.014 seconds, 2 ms and
12 ms attempt latencies, mean 7 ms, strict 1/10/100/1000 ms thresholds and correct
decimal/binary throughput. Additional ticks 1000/1100/1200/1300 yield sum 4600,
mean 1150, P50 upper 1103 and P95 capped at 1300. The histogram uses nearest rank
with upper-bin estimates, at most 1/64 relative bin width plus tick quantization.
1.5 million inserted samples exercise fixed memory without the benchmark sample cap.

Coverage fixtures distinguish repeated/partial byte transfers from unique complete
reads, terminal logical failures from unverified regions, and unattempted bytes.
CRC/access/removal/unsupported/partial/timing/oversized replies have distinct tests.
Recovery can produce completed coverage with earlier error events; that is expressly
not an error-free or physical-health assertion. Small synthetic export fixtures are
parsed as JSON/CSV; secret sector markers never appear in output. Event-drop counters,
retry/subdivision caps, high offsets and end-of-device boundaries are tested.

SMART orchestration uses mocked access-0 health collection before/after the read
loop. Critical warning, temperature, spare/endurance and exact error counters remain
raw plus converted/state. Comparisons require matching model, firmware, protocol
scope and final identity verification; counter increases are not attributed to the
scan. Real SMART/raw-device integration in the new path remains manually unvalidated.

## Remaining limitations / unresolved validation

- **Medium, hardware validation:** no real raw GENERIC_READ handle or sector read was
  exercised. Native-call mocks test application policy, not driver access rights,
  actual cancellation timing, mounted-volume tail behavior or all topology variants.
  The original manual recommendation was a 64 MiB Sabrent check at 32 MiB/s.
- **Medium, driver trust/liveness:** a blocked driver/health query can delay exit;
  cancellation is best effort. There is no unsafe timeout-based memory release.
  A malicious kernel/administrator, hidden bridge aggregation, and same-number/
  same-capacity replacement are outside the verified identity model.
- **Informational, measurement/privacy:** live volumes are not snapshots, caches and
  TRIM/FTL obscure physical media access, raw memory can exist in OS paging/dumps,
  and SMART changes may reflect other activity. Histogram estimates/event caps are
  explicit. A full logical scan cannot certify physical NAND or data correctness.
- **Informational, portability:** no clean Windows VM, MSVC run, sanitizer runtime,
  destructive hardware fault or privileged test was performed. Known unsupported
  bus/geometry configurations are rejected instead of bypassed.

There are no deliberately deferred known application write paths in scan mode.
These residual limits remain; passing mocks does not justify a production-security
claim. The source, fixtures and evidence are ready for independent external review.

## Phase 7 test ledger and artifact

The cumulative benchmark-test cap was **67,108,864 bytes (64 MiB)** including reruns.
The two complete suites each reported:

| Test | Debug bytes | Release bytes |
| --- | ---: | ---: |
| suite_smoke | 3,166,208 | 3,166,208 |
| exports | 2,105,344 | 2,105,344 |
| async_smoke | 5,341,184 | 5,341,184 |
| io_smoke | 4,214,784 | 4,214,784 |
| console_cancel | 1,048,576 | 1,048,576 |
| All other tests, focused reruns and static analysis | 0 | 0 |
| **Total per configuration** | **15,876,096** | **15,876,096** |

**Actual Phase 7 benchmark writes: 31,752,192 bytes. Scan writes: 0. Real raw scan
reads: 0. Live health queries during this phase: 0.** Existing owned temporary files
were removed with cleanup verification. Mocked bytes are not counted as physical
I/O. This ledger excludes source/build/report/evidence files, filesystem metadata,
OS activity and physical NAND amplification. Focused reruns added no benchmark writes.

- Release: `build/mingw-release/diskpulse.exe`, **295,929 bytes**.
- SHA-256: `271E296C4C172B49DC137B6AF9CEFC3D032FED4EEA20E8A1D96578BE81E820D7`.
- Direct DLL imports: **KERNEL32.dll**, **msvcrt.dll**. No CLion/MinGW runtime DLL.
- PE flags include DYNAMIC_BASE and NX_COMPAT; these are mitigations, not certification.
- The executable-only copy in `build/phase7-evidence/standalone/` ran `--version`
  successfully, with no adjacent DLLs or PATH changes. It did not scan or benchmark.
- Evidence: `build/phase7-evidence/ctest-debug.log`, `ctest-release.log`, final safe
  rerun logs, build/analyzer logs, `release-pe.txt`, `write-ledger.json`,
  `source-sha256.csv`, and the standalone executable. Preserve these ignored build
  artifacts alongside the source for external review.
