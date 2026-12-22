# Phase 7.2 independent-review remediation

[Audit index](README.md) · [Development history](../development-history.md)

> Historical record for Phase 7.2. File names, line numbers, build paths and validation
> results refer to the reviewed snapshot. See the [current guides](../README.md) for usage.

Version **0.7.2-phase7.2** addresses the six supplied findings against the actual
Phase 7.1 source. All 31 existing tests are retained, with relevant expectations
corrected; `unit_scan_hardening` brings the total to **32**. Clean Debug and Release
builds passed **32/32 CTests each**, with warnings as errors. A clean GCC
`-fanalyzer` build completed without diagnostics. No actual raw-device scan,
live SMART/temperature query, elevation, dependency installation, PATH change or
Windows security-setting change was performed. No Phase 8, ATA/HDD backend or GUI
work was introduced. Earlier [audit records](README.md) describe the policies in effect
at the time. This review covers NVMe-only scans and the revised pacing and stop rules.

## Finding-by-finding disposition and exact source locations

Line numbers refer to the final source manifest included in the review archive.

| Finding / severity | Root cause and remediation | Final implementation | Regression evidence |
| --- | --- | --- | --- |
| 01 / medium: overly broad device allowlist | Scan policy accepted nine bus types. `supported_bus` now accepts only BusTypeNvme, with existing descriptor/geometry/identity gates intact. Benchmark and standalone health handling are unchanged. | `src/scan_device.c:18`, `supported_bus`; validation in `dp_scan_device_open` | `test_scan_device.c` rejects USB, SATA, ATA, SAS, SCSI, SD, MMC, UFS, RAID, virtual, file-backed virtual, Spaces, iSCSI and unknown before any data read. |
| 02 / medium: native reader lacked authorized-range gate | Capacity alone allowed a direct backend call outside the requested range. The native reader caches validated start/exclusive end and checks both authorization and capacity using subtraction before seek/read. | `src/scan_device.c:24`, `native_read`; cached bounds at line 180 in `dp_scan_device_open` | Exact start/end, before-start, exclusive-end, crossing, nonzero offsets, UINT64 overflow, INT64-end boundary, full scans, caller-option mutation, and actual engine retries/subdivisions through mocked native reads. The old out-of-range-success assertion was removed. |
| 03 / low: incomplete SMART comparison | Snapshot arrays omitted Data Units Read/Written. Both exact 128-bit decimal counters are added; raw range/canonical form is checked for comparisons. No subtraction, uint64 narrowing or claim of scan-only traffic is made. | `src/scan_run.c:37`, `health_sample`; `src/scan_report.c:148`, `counter_text_valid`, and line 156, `health_trend` | Worker selection tests, JSON/CSV values above uint64, uint128 maximum, possible saturation, decrease/reset, unavailable fields and out-of-range decimal input. |
| 04 / low: missing thermal protection | Added explicit opt-in, bounded settings, a SMART-only access-0 poll, target binding and fail-closed stops. No controller thermal setting is changed. | `src/scan_cli.c:33`, `dp_scan_parse_cli`; `src/health_io.c:40`, `dp_health_temperature_query`; `src/scan_device.c:50`, `native_temperature`; `src/scan_engine.c:152`, `temperature_check` | Initial/due/final polls, hot and below-threshold samples, query loss, invalid/unreported values, target mismatch, cleanup failure, cancellation, pacing waits, delayed driver return, query allowlist, no Identify/Error-log polling and text/JSON/CSV. |
| 05 / medium: no consecutive-initial-error stop | Recovery caps did not stop a long run of failing base requests. Default 16, configurable 1..1024, counts only initial top-level failures; only initial complete success resets. Threshold stops before recovery of that block and preserves unscanned remainder. | `src/scan_engine.c:341`, initial-success reset; line 353, initial-error count; line 367, breaker in `region_read` | CRC, READ_FAULT, TIMEOUT and IO_DEVICE runs stop after 16; reset by a successful initial block; retry/subdivision successes do not reset; limit 1; coverage and prior events preserved. |
| 06 / low: initial/final pacing semantics | Requests were charged only before the next submission, allowing an unpaid first/final block. Every request now prepays an exact integer-QPC interval from the preceding actual admission; old schedule credit cannot accumulate. | `src/scan_engine.c:182`, `fraction_ticks`; line 196, `pace`; `region_read` records actual admission | One-block/short scans, first/last requests, failures/retries/subdivisions, wait cancellation, slow-read catch-up bound, integer multiplication overflow and unrepresentable deadline. |

## Precise protection and measurement contracts

**Range and bus:** the sole raw scan open still uses GENERIC_READ, OPEN_EXISTING
and NO_BUFFERING (`src/scan_device.c:148`). The raw ReadFile at line 39 remains
private, gated by readiness, logical alignment, physical buffer alignment, capacity
and the cached authorized interval. Every rejected direct-call range in tests
leaves both seek and read call counts unchanged. Full scan authorization is
`[0,capacity)` only when explicitly selected. Driver-reported BusTypeNvme is the
policy boundary, not cryptographic proof of underlying physical hardware.

**Temperature:** `--temperature-limit C` explicitly enables monitoring; accepted
integer bounds are 30..85 C. Interval is 1..300 seconds, default 10, measured from
completion of the previous poll. An interval without a limit is rejected. These
bounds are configuration policy, not manufacturer temperature ratings. Poll before
the first data read, when due between requests/during pacing waits, and after the
last read if due. A 65 C limit stops at 339 K (65.85 C), not 338 K (64.85 C).
Missing, invalid, unsupported, identity-mismatched or unclosed monitoring stops as
`temperature_unavailable`, exit 4. Threshold stops as `thermal_stop`, exit 6, with
no invented media error. Raw remaining coverage stays unscanned when not attempted.
If a due final poll is hot, coverage can already be 100% while status is thermal_stop.

The poll opens the expected disk with access 0 at `src/health_io.c:55`, verifies
number/model/firmware, queries controller SMART log 0x02 once, rechecks number and
closes with error propagation. The enclosing native callback rechecks raw-target
number/capacity/volume mapping around it. No Identify, Error Information log,
namespace retry, RAE downgrade, self-test or thermal-setting command is in this
entry point. Before/after snapshots retain their existing behavior and can be
disabled by `--no-health`; explicitly enabled monitoring remains active.

**Error breaker:** a complete initial success resets the count; retry/subdivision
success does not. A partial initial read also increments it. On the Nth consecutive
eligible initial failure, the current block is marked unreadable or unverified,
no retry/subdivision of that block is issued, and the rest remains unscanned.
`consecutive_error_limit` returns exit 6 and retains the underlying Windows error.
Fatal access, invalid-parameter/response, unsupported or removal cases still stop
immediately. The extra-request cap is checked before pacing an ineligible child.
This bounds sequences of returned errors, not the duration of one blocked request.

**Pacing:** for request i with n bytes, admission must occur at least
`ceil(n * frequency / rate)` ticks after the previous actual admission (scan start
for request 1). Failed/retry/subdivision requests all consume admission time. No
initial/final block is exempt, and unused time from a slow read/poll cannot finance
a multi-request catch-up burst. Cumulative admitted bytes since start are bounded
by rate times elapsed QPC time; an arbitrary time window admits at most that
rate allowance plus one configured block at its boundary. This is a logical
admission bound, not an instantaneous physical-link bandwidth cap. Tick/Sleep
rounding may lower throughput. Integer arithmetic uses an overflow-safe portable
fraction calculation; an unrepresentable deadline fails before I/O.

**Measurements and counters:** in-scan polls, pacing, scrubbing and progress are
included in elapsed scan time; individual read latency excludes them. Setup and
before/after health snapshots remain excluded. A synthetic 100 ms poll plus a
10 ms read reports 110 ms elapsed and 10 ms read latency. Data-unit comparisons
retain exact decimal strings, treat decreases as possible resets and unchanged
maximum counters as potentially saturated, and leave unavailable fields uncompared.
No wrapping delta is calculated. Controller-wide changes are not attributed solely
to DiskPulse. [Windows SMART field definitions](https://learn.microsoft.com/windows/win32/api/nvme/ns-nvme-nvme_health_info_log)
specify Kelvin temperature and 128-bit Data Units; the existing 512,000-byte
quantized-unit interpretation is preserved.

## Tests and development verification

- All 31 prior CTest registrations remain; one new test target is added. Expected
  native out-of-range success and unlimited failure-scan behavior were corrected.
  The old 300-error bounded-record test now explicitly opts into a 1024 error limit.
- New `tests/test_scan_hardening.c` uses deterministic clocks/readers/polls and no
  device APIs. Tests include a 4 KiB request at 1 MiB/s and 1 kHz QPC admitted at
  tick 4; two requests at ticks 4/8; retry admission through tick 16; and a slow
  first read with later starts 4/104/108, demonstrating no saved burst credit.
- The fraction-overflow path is checked independently against
  `ceil(512*(2^64-1)/2^20) = 9007199254740992` and
  `ceil((2^64-1)/768) = 24019198012642646`. A whole-deadline overflow stops before read.
- Native mock tests exercise cached authorization during retries/subdivision,
  target changes around polls and successful cleanup on every tested rejection.
  Health boundary mocks reject any poll that requests Identify/Error log or another
  scope. No test introduces actual physical-media faults.
- The first focused pacing assertion exposed an unnecessary extra millisecond in
  the old sleep-rounding expression; this was corrected to ceiling rounding. That
  failed focused run and its rerun wrote zero benchmark bytes. Final clean full
  suites passed without a storage-test rerun; no warning suppression was added.

## Review against the original Phase 7 specification

Independent scan dispatch, explicit target/range/full authorization, physical versus
volume coverage, QD1 unbuffered reads, identity/geometry gates, cancellation without
live-buffer release, bounded histograms/maps/events, error classifications, progress,
NVMe status/ELPE reporting and stdout/stderr separation remain present. This review
corrects the identified NVMe policy, authorization and protection gaps without
adding another scan mode or data-integrity test. Benchmark engines and standalone
health CLI/query selection remain unchanged; only a dedicated temperature-query
entry point and comparison validator are added to health modules.

Known limits remain explicit: no live raw-scan/thermal hardware validation, sensor
staleness/firmware honesty, driver/cancellation liveness, live-volume consistency,
hidden virtualization/topology and same-identity replacement, event truncation and
approximate percentile bins. Raw contents are scrubbed and never exported, but
OS paging/kernel buffers/crash dumps are outside application control. A blocked
read, query, output operation or scheduling delay can postpone thermal checks.
Neither successful scanning nor SMART proves physical NAND or stored-data correctness.
The prior Sabrent error-log increase remains unattributed; this phase performs no
live query experiment to assign a cause. No unrelated feature was added.

## Actual Phase 7.2 write ledger and Release

Declared cumulative benchmark cap: **67,108,864 bytes (64 MiB)** including reruns.

| Execution | Actual completed benchmark bytes |
| --- | ---: |
| Debug full CTest, 32/32 passed | 15,876,096 |
| Release full CTest, 32/32 passed | 15,876,096 |
| Focused/new mocks, analysis, synthetic reports and version check | 0 |
| **Total** | **31,752,192** |

Per full suite: suite smoke 3,166,208; exports 2,105,344; async smoke 5,341,184;
synchronous smoke 4,214,784; console cancellation 1,048,576. Existing temporary-file
cleanup passed. **Actual raw scan reads/writes: 0. Live health/temperature polls: 0.**
Source/build/report/archive/evidence writes, filesystem metadata, OS activity and
NAND write amplification are outside this application-data ledger. Normal benchmark
metadata queries remain allowed; they are not raw scans or live SMART experiments.

- Release: `build/mingw-release/diskpulse.exe`, **312,242 bytes**.
- SHA-256: `F6FA7A0F3B91C645E6F5DC7B07FF3271B1F824F713263A55929B41EB617D7B8C`.
- Imported DLLs: **KERNEL32.dll**, **msvcrt.dll**; no new runtime dependency.
- Evidence: `build/phase72-evidence/` contains clean build/analyzer logs, full CTest
  logs, synthetic thermal reports, PE imports, source manifest, write ledger and
  an executable-only version-check copy. No clean-VM/MSVC/sanitizer claim is made.
- Review archive: `build/phase72-evidence/DiskPulse-0.7.2-source.zip`. Its contents
  are selected explicitly from source/tests/docs plus review metadata, with no IDE
  settings, build cache, unrelated personal files or executable. Per-entry SHA-256
  verification checks the archive against the working-tree manifest. The archive's
  own SHA-256 is kept beside it, avoiding a self-referential archive hash.

All six supplied findings are remediated in source and regression tests. The
remaining driver/hardware limits are not treated as resolved by mocks. This source
is prepared for follow-up independent review, not certified completely secure or
production-ready.
