# DiskPulse audit record

## Phase 8 internal audit - owned-file data integrity

Version **0.8.0-phase8** adds independent verification of newly created temporary
files. All 32 prior CTests are preserved. Debug/Release passed the complete **41/41
tests** with warnings as errors. A final native-readiness defense was then validated
by **35/35 focused tests in each build**, including the owned-file integrations;
additional test-only timing/mismatch assertions passed with zero data writes.
GCC static analysis completed cleanly and the final native change was reanalyzed.
No installation, PATH/security change, elevation or raw scan was performed.

### Scope and implementation

Added `include/integrity.h`, `src/integrity_cli.c`, `integrity_pattern.c`,
`integrity_file.c`, `integrity_engine.c`, `integrity_report.c`, `integrity_run.c`,
`INTEGRITY.md`, five new unit-test targets and owned-file/CLI/guard/export fixtures.
The common audited directory pin/space checks have narrow exported wrappers;
strict verification-only NTFS/single-extent/NVMe qualification was added to the
metadata module. Existing SMART comparison logic was exposed as pure helpers.
Benchmark write/sharing policy, standalone health behavior and scan scheduling
remain unchanged. Main/help/version/build configuration and documentation were updated.

The verifier uses two aligned bounded buffers, sequential QD1/T1 I/O, an exact
counter/offset/pass/seed-based pattern, complete byte comparison, bounded mismatch
records and optional diagnostic rereads. It writes a fresh owned file for every
pass and stops primary work on the first I/O error or mismatching block. It never
repairs data or clears a mismatch after a successful reread. Pattern specification,
known-answer vectors and exact result/exit semantics are in INTEGRITY.md.

### Security-sensitive call-site inventory

These line numbers describe the final source manifest, not earlier audit versions.

| Source / function / line | Sensitive operation and guard |
| --- | --- |
| `src/main.c:12`, verify dispatch | Dedicated mode before scan/health/benchmark; incompatible options rejected |
| `src/integrity_cli.c:11`, `dp_verify_plan` | Overflow-safe size*passes, bounds, directory syntax and sufficient explicit budget before creation |
| `src/integrity_engine.c:183`, `dp_verify_execute` | Requires confirmation and valid plan before backend open; one cumulative ledger across passes |
| `src/integrity_pattern.c:26`, `dp_verify_reserve`; `integrity_engine.c:89` | Reserves full request before native submission; no refund on failed/partial/cancelled operations |
| `src/integrity_file.c:86`, `file_open` | Revalidates plan, confirmation, pass bounds and ledger binding; cached readiness false until all ownership checks pass |
| `src/io_engine.c:321` / `:323`, pin/space wrappers | Reuse existing ancestor pins, native drive mapping, volume GUID and conservative free-space reserve |
| `src/disk_info.c:183`, `dp_verify_nvme_volume` | Fixed local NTFS, one extent, one disk, verified native NVMe; returns metadata only |
| `src/disk_info.c:195` / `:205` | Raw metadata opens: desired access 0, OPEN_EXISTING; never returned to the verification engine |
| `src/disk_info.c:197` / `:207` / `:211` | Only volume extents, device number and device-property queries; checked byte counts and close results |
| `src/integrity_file.c:127`, `file_open` | Only verification write-capable file factory: generated path, CREATE_NEW, READ/WRITE/DELETE, READ sharing, NO_BUFFERING, DELETE_ON_CLOSE, OPEN_REPARSE_POINT |
| `src/integrity_file.c:24`, `check_handle` | Full file ID/volume serial, regular file, link count, forbidden attributes, target volume and expected length |
| `src/integrity_file.c:144`, `file_open` | DuplicateHandle with GENERIC_READ only and options 0; retains original file object, not write-capable handle rights |
| `src/integrity_file.c:148`, `file_transfer` | Requires complete readiness, owned creation, guard, correct phase, authorized aligned range, fresh single-use reservation and sequential write offset; free-space/identity/length/cancellation checks |
| `src/integrity_file.c:171`, `file_transfer` | WriteFile/ReadFile only on owned file handles; never a raw-device handle; partial/error response poisons further data transfers |
| `src/integrity_file.c:183`, `file_flush` | FlushFileBuffers only after complete writing and identity/length checks; cancellation checked before flush |
| `src/integrity_file.c:186`, `file_reopen` | Disable readiness, close writer successfully, validate guard/target, then ReOpenFile |
| `src/integrity_file.c:199`, `file_reopen` | GENERIC_READ only, NO_BUFFERING, full sharing to coexist with guarded original object; ID/size/volume/alignment checked before readiness resumes |
| `src/integrity_file.c:57`, `file_close` | Close acquired handles, retain close errors, exact FILE_NOT_FOUND probe while pins held; no named/path deletion or broad cleanup |
| `src/integrity_engine.c:226` / `:229` | Clear actual/expected data at phase boundary and before releasing allocation; synchronous calls have returned |
| `src/integrity_run.c:46`, controller loop | CancelSynchronousIo plus token and join; no forced worker termination or premature buffer release |

The preserved raw scan open remains GENERIC_READ (`src/scan_device.c:148`) and
health opens remain access 0 (`src/health_io.c:55` / `:119`). Production WriteFile
sites are restricted to benchmark-owned files and the new verification-owned file.
Search/review found no new write-capable raw handle, modifying storage IOCTL,
DeleteFile, CREATE_ALWAYS/TRUNCATE_EXISTING, registry/service/driver change,
network/telemetry API, application process launch or automatic privilege escalation.
Test harness subprocesses are not part of the production executable.

### Reopen model and validation

Closing every handle before opening a filename again would lose both deletion
lifetime and substitution protection. The implemented model retains a read-only
duplicate of the original CREATE_NEW file object. The original object shares READ
only, so it continues to deny other write/delete opens while the duplicate exists.
The duplicate itself is granted GENERIC_READ, not DUPLICATE_SAME_ACCESS. After flush,
the only write-capable data handle is closed before a new read-only ReOpenFile call.
The new reader must share READ/WRITE/DELETE because the original file object still
records its original access modes. That sharing mask does not remove the original
object's deny-write/delete protection. There is no name lookup to obtain a different
file for verification and no writable data handle remains in the read phase.

An empty-file native guard probe succeeded with zero data writes: competing write
and delete opens were denied after writer closure; a new read-only unbuffered handle
identified the same file; cleanup was verified. Small native data tests then verified
two fresh passes and a final short aligned block with write-through. Mocks assert the
exact access/disposition/sharing masks, writer closure before reads, identity/length
revalidation, closure failures and rejection of a direct write after failed guard
initialization. This is validation on local NTFS, not a universal driver guarantee.
ReFS and other filesystems are intentionally unsupported in this phase.

### Findings and remediation

| ID / severity | Finding, impact and fix | Evidence |
| --- | --- | --- |
| P8-01 high, design risk | A close-all/path-reopen design could delete the file early or allow substitution. Replaced with the persistent reduced-rights guard and by-handle read-only reopen; existing deny-write/delete safety retained. | Native empty guard test, native owned-file smoke, mask/ID/sharing mocks |
| P8-02 medium | Engine authorization alone was insufficient defense if an internal caller ignored partial initialization. Added native readiness/phase/owned/guard checks and single-use cumulative reservation consumption. | Direct backend call after duplicate failure cannot write; reused/missing reservation cannot issue data I/O |
| P8-03 medium | Timing failure after I/O could obscure completed writes; timing failure after comparison could hide the original mismatch. Record valid transfer counts before timing failure and preserve mismatch as primary before comparison timing completes. | Clock failure after write retains 4 KiB reserved/transferred/successful; clock failure after mismatch retains exit 7 plus secondary timing failure |
| P8-04 medium | Cancellation during blocking preflight could allow another data call. Added checks immediately before data I/O, creation and transition steps, preserving reservations. | Mock cancellation in write/read/monitor paths; source trace; existing console cancellation regression preserved |
| P8-05 medium | Cleanup and optional metadata/health close failures must not be reported as complete success. Propagate close errors independently, block unsafe continuation, retain primary cause, and return cleanup failure. | Writer/reader/guard/metadata close failure tests; separate health cleanup fields |
| P8-06 low | A DOS-only leftover-file path could identify the wrong namespace after drive-letter reassignment. Preserve the original volume-GUID path for cleanup-failure diagnosis; never delete it by name. | Native-path construction review; actual cleanup checks use canonical GUID paths |
| P8-07 low | Structured reports could overstate success if counts were internally inconsistent. Validate ledger, pass accounting, compared/read bytes, mismatch-record bounds and success conditions before serialization. | Invalid counters/capacities and JSON/CSV precision/mismatch/diagnostic consistency tests |

These are internal development findings, not claims of proven exploitation of prior
releases. No known unresolved critical/high finding remains from this scoped review.
Passing tests does not establish complete security or production readiness.

### Test coverage and remaining limits

The 41-test suite includes all previous 32 tests plus CLI/pattern/engine/native/report
unit tests, synthetic export parsing, the empty guard test, native owned-file smoke
and real CLI JSON/CSV smoke. New fixtures cover explicit authorization, insufficient
and cumulative budgets, integer overflow, final aligned blocks, known-answer vectors,
independent offset/pass generation, bit/multibyte/whole-block corruption, wrong-offset
and stale-pass data, partial transfers, flush/reopen failures, identity/length changes,
unsafe path/attributes, open/close failures, cancellation, thermal/unavailable monitoring,
bounded mismatch records, buffer clearing, cleanup and non-success mismatch exits.
Every new real-data test uses an exclusively owned temporary file in a project build
directory. Corruption/fault injection is in mock memory only. No raw scan or live
SMART/thermal query was executed in Phase 8; required read-only metadata qualification
remained enabled for native file tests.

The complete Debug and Release suites passed 41/41. After the native readiness
refinement, 35/35 focused tests passed in each configuration, including all unit and
export tests plus the new owned-file tests; unchanged benchmark storage tests were
not repeated. Subsequent timing/mismatch test-only additions passed 3/3 in each build
without changing executable bytes. GCC analysis was clean before and after the native
refinement. No new sanitizer/compiler was installed; MSVC and clean-VM testing are
not claimed. Source/API review, mocks and small NTFS tests do not cover every driver,
filesystem race, device-removal path, hostile administrator/kernel or power failure.

The application trusts Windows handle/sharing contracts and driver data. Other readers
can delay deletion; privileged namespace changes and post-close replacement races
cannot be eliminated. Exact cleanup failure never triggers deletion of a replacement
or arbitrary path. Blocks may be served from firmware caches; flush/unbuffered I/O
cannot prove power-loss persistence. RAM/CPU/PCIe/driver/controller/firmware/NAND faults
can all cause mismatches, and this feature cannot isolate the component. Failed-run
timing fields may contain only completed intervals; they are not valid performance
scores. Pattern v1 is non-cryptographic. Physical coverage and secure deletion are
not claimed. No persistent-file mode or full-capacity destructive testing was added.

### Actual cumulative Phase 8 write ledger

The declared cap was **67,108,864 bytes (64 MiB)** across benchmark and verification
integration writes, including all development reruns.

| Execution | Benchmark bytes | Verification bytes | Combined bytes |
| --- | ---: | ---: | ---: |
| Empty guard probe, unit/mock/export fixtures, analysis | 0 | 0 | 0 |
| Initial Debug owned-file smoke | 0 | 327,680 | 327,680 |
| Debug full CTest | 15,876,096 | 458,752 | 16,334,848 |
| Release full CTest | 15,876,096 | 458,752 | 16,334,848 |
| Debug final guard checks | 0 | 458,752 | 458,752 |
| Release final guard checks | 0 | 458,752 | 458,752 |
| Final test-only timing checks | 0 | 0 | 0 |
| **Total** | **31,752,192** | **2,162,688** | **33,914,880** |

Each verification smoke writes 327,680 bytes (two 64 KiB passes plus one 192 KiB
file with a short final block). Each CLI smoke writes 131,072 bytes (64 KiB JSON
and CSV runs). Existing benchmark per-suite accounting remains: suite 3,166,208;
exports 2,105,344; async 5,341,184; synchronous 4,214,784; console cancellation
1,048,576. Native data-write requests completed fully; reported bytes matched the
reserved test caps. Partial/failing writes were simulated and wrote zero real data.
Cleanup checks passed. No actual raw-device data reads/writes or live health queries
were issued by this phase's new diagnostics tests. Filesystem metadata, OS/background
I/O, build/source/report/archive writes and NAND amplification are outside the
application test-data ledger and are not claimed to be zero.

### Release, archive and Phase 9 deferral

- Final Release: `build/mingw-release/diskpulse.exe`, **376,345 bytes**.
- SHA-256: `171A7E616CB039CF0EDCFDEA04AB6B2F2A62D2461E5B783F3EF66EB86970ACAD`.
- Direct imported DLLs: **KERNEL32.dll**, **msvcrt.dll**; no new runtime DLL.
- Evidence: `build/phase8-evidence/` has full/focused CTest and analyzer/build logs,
  the initial guard/data transition evidence, synthetic corruption JSON/CSV,
  PE imports, write ledger and source hashes.
- Review archive: `build/phase8-evidence/DiskPulse-0.8.0-source.zip` with SHA-256
  sidecar and per-entry verification. Only explicitly selected source/tests/docs
  and review metadata are included, not IDE settings, build caches, unrelated
  personal files, raw device contents or an executable.

The owner supplied Phase 7.3 full Sabrent scan results; they were not rerun here.
Its throughput shortfall at some configured block/rate combinations is recorded as
a deferred Phase 9 investigation, with Windows Sleep granularity a suspected cause.
No scan-pacing or Windows timer change was made. `src/scan_engine.c` retains SHA-256
`75B4985931050630954E55E4B11902D94982BE72C7E0F79E84A797F5332E722F`.
Phase 9, GUI, ATA/HDD support, secure erase and persistent-file verification remain
unimplemented. The source and evidence are ready for independent review.

## Phase 7.2 independent-review remediation

Version **0.7.2-phase7.2** addresses the six supplied findings against the actual
Phase 7.1 source. All 31 existing tests are retained, with relevant expectations
corrected; `unit_scan_hardening` brings the total to **32**. Clean Debug and Release
builds passed **32/32 CTests each**, with warnings as errors. A clean GCC
`-fanalyzer` build completed without diagnostics. No actual raw-device scan,
live SMART/temperature query, elevation, dependency installation, PATH change or
Windows security-setting change was performed. No Phase 8, ATA/HDD backend or GUI
work was introduced. Earlier entries below are historical and do not override the
current NVMe-only scan policy or current pacing/stop semantics.

### Finding-by-finding disposition and exact source locations

Line numbers refer to the final source manifest included in the review archive.

| Finding / severity | Root cause and remediation | Final implementation | Regression evidence |
| --- | --- | --- | --- |
| 01 / medium: overly broad device allowlist | Scan policy accepted nine bus types. `supported_bus` now accepts only BusTypeNvme, with existing descriptor/geometry/identity gates intact. Benchmark and standalone health handling are unchanged. | `src/scan_device.c:18`, `supported_bus`; validation in `dp_scan_device_open` | `test_scan_device.c` rejects USB, SATA, ATA, SAS, SCSI, SD, MMC, UFS, RAID, virtual, file-backed virtual, Spaces, iSCSI and unknown before any data read. |
| 02 / medium: native reader lacked authorized-range gate | Capacity alone allowed a direct backend call outside the requested range. The native reader caches validated start/exclusive end and checks both authorization and capacity using subtraction before seek/read. | `src/scan_device.c:24`, `native_read`; cached bounds at line 180 in `dp_scan_device_open` | Exact start/end, before-start, exclusive-end, crossing, nonzero offsets, UINT64 overflow, INT64-end boundary, full scans, caller-option mutation, and actual engine retries/subdivisions through mocked native reads. The old out-of-range-success assertion was removed. |
| 03 / low: incomplete SMART comparison | Snapshot arrays omitted Data Units Read/Written. Both exact 128-bit decimal counters are added; raw range/canonical form is checked for comparisons. No subtraction, uint64 narrowing or claim of scan-only traffic is made. | `src/scan_run.c:37`, `health_sample`; `src/scan_report.c:148`, `counter_text_valid`, and line 156, `health_trend` | Worker selection tests, JSON/CSV values above uint64, uint128 maximum, possible saturation, decrease/reset, unavailable fields and out-of-range decimal input. |
| 04 / low: missing thermal protection | Added explicit opt-in, bounded settings, a SMART-only access-0 poll, target binding and fail-closed stops. No controller thermal setting is changed. | `src/scan_cli.c:33`, `dp_scan_parse_cli`; `src/health_io.c:40`, `dp_health_temperature_query`; `src/scan_device.c:50`, `native_temperature`; `src/scan_engine.c:152`, `temperature_check` | Initial/due/final polls, hot and below-threshold samples, query loss, invalid/unreported values, target mismatch, cleanup failure, cancellation, pacing waits, delayed driver return, query allowlist, no Identify/Error-log polling and text/JSON/CSV. |
| 05 / medium: no consecutive-initial-error stop | Recovery caps did not stop a long run of failing base requests. Default 16, configurable 1..1024, counts only initial top-level failures; only initial complete success resets. Threshold stops before recovery of that block and preserves unscanned remainder. | `src/scan_engine.c:341`, initial-success reset; line 353, initial-error count; line 367, breaker in `region_read` | CRC, READ_FAULT, TIMEOUT and IO_DEVICE runs stop after 16; reset by a successful initial block; retry/subdivision successes do not reset; limit 1; coverage and prior events preserved. |
| 06 / low: initial/final pacing semantics | Requests were charged only before the next submission, allowing an unpaid first/final block. Every request now prepays an exact integer-QPC interval from the preceding actual admission; old schedule credit cannot accumulate. | `src/scan_engine.c:182`, `fraction_ticks`; line 196, `pace`; `region_read` records actual admission | One-block/short scans, first/last requests, failures/retries/subdivisions, wait cancellation, slow-read catch-up bound, integer multiplication overflow and unrepresentable deadline. |

### Precise protection and measurement contracts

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

### Tests and development verification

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

### Review against the original Phase 7 specification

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

### Actual Phase 7.2 write ledger and Release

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

## Phase 7.1 corrective audit - December 2, 2026

Version `0.7.1-phase7.1` addresses the owner's non-elevated `--disk 1` scan failure
and audits the query/lifetime paths before any elevated testing. The owner observed
ERROR_ACCESS_DENIED with zero requests, but the Phase 7 report displayed disk 0 and
`handles closed: no`. No real raw-device scan or live NVMe query was performed during
this corrective audit. The evidence below distinguishes observed behavior, source
and mock evidence, and unresolved driver-level attribution.

### Root causes and fixes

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

### Target trace and failure contract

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

### Raw-access call-site inventory (final 0.7.1 sources)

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

### NVMe error-log investigation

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

### Regression coverage, validation and write ledger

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
in the Phase 7.1 evidence directory and README. GCC static analysis was rebuilt from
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

## Phase 7 addendum - read-only logical scan

Version `0.7.0-phase7` adds a separate synchronous QD1 raw-read path. The existing
24 tests remain and six scan tests were added. Debug/Release each passed 30/30;
after final scan topology/report refinements, all 23 tests without benchmark writes
passed again in both builds. Warnings remained errors, and the installed GCC
`-fanalyzer` passed for all production sources, with the changed files reanalyzed.
No warning suppression, dependency installation, PATH change, elevation request,
real raw scan, full-device read, destructive test, Phase 8 or GUI work occurred.

### Scope and changed files

- Added `include/scan.h`, `src/scan_cli.c`, `src/scan_device.c`, `src/scan_engine.c`,
  `src/scan_run.c`, `src/scan_report.c`, and `SCAN.md`.
- Added `tests/test_scan_cli.c`, `test_scan_engine.c`, `test_scan_device.c`,
  `test_scan_report.c`, `test_scan_run.c`, `scan_fixture.h`, `test_scan_exports.ps1`.
- Updated main mode dispatch, benchmark help/version, CMake, health parser/report
  declarations and status descriptions, health ELPE fixtures, CLI/export version
  expectations, README, SECURITY and HEALTH documentation.
- Benchmark file/IOCP engines, write reservations and filesystem hardening were
  preserved and tested. No raw scan handles flow into the benchmark write engine.

### Findings and remediation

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

### Read-only and lifetime review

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
topologies fail closed. Official Windows sources and scope limits are in SCAN.md.

The generic scanner has only a read callback; the raw handle is private. Its single
worker does synchronous reads and clears buffers after each returned operation.
The control thread requests cancellation and waits for return before any close/free.
QPC failure, oversized byte response, output error, fatal request error and allocation
failure stop safely. No raw data is placed in event/report structures. All arrays
are bounded; one buffer <=16 MiB plus alignment, 4,097 latency bins, three event
lists of 256 each, 256 map regions and a 1 MiB serialization limit.

### Measurement verification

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

### Remaining limitations / unresolved validation

- **Medium, hardware validation:** no real raw GENERIC_READ handle or sector read was
  exercised. Native-call mocks test application policy, not driver access rights,
  actual cancellation timing, mounted-volume tail behavior or all topology variants.
  Initial manual recommendation is the 64 MiB, 32 MiB/s Sabrent check in SCAN.md.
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

### Phase 7 test ledger and artifact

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

Earlier phase records below describe historical artifacts and validation scopes;
their hashes and test counts do not describe the current Phase 7 executable.

## Phase 6 addendum — native health diagnostics

Phase 6 (`0.6.0-phase6`, validated 2026-11-30; documentation finalized 2026-12-01) preserves the benchmark hardening and all 19
existing tests below. It adds a separate query-only mode, four C test targets and
a synthetic JSON/CSV integration test. **Debug and Release passed 24/24 tests**;
the installed GCC static-analysis build completed with warnings as errors and no
diagnostics. No warning was disabled, dependency installed, PATH/configuration
changed, privilege escalation requested, surface scan/self-test started, or GUI built.
At completion of Phase 6, Phases 7 and 8 remained unstarted; the Phase 7 addendum above supersedes that status.

### New source and safety review

- `src/health_cli.c`: exact target selection, numeric bounds, incompatible-argument
  rejection, independent dispatch and output-error handling.
- `src/health_io.c`: only access-0 OPEN_EXISTING handles and an explicit query
  allowlist; disk-number/type verification, bounded enumeration and ELPE gating.
- `src/health_parse.c`: byte-based untrusted-input parsers, strict descriptor bounds,
  portable exact counters, temperature conversion and transparent assessment rules.
- `src/health_report.c`: text/JSON/CSV, bounded serialization, raw/converted/state
  distinctions, exact numeric strings and privacy allowlisting.
- `include/health.h`, `include/nvme_compat.h`: bounded data model and compile-time
  ABI size/alignment/offset/constant checks against installed Windows headers.
- New tests: `test_health.c`, `test_health_cli.c`, `test_health_io.c`,
  `test_health_report.c`, `health_fixture.h`, `test_health_exports.ps1`.
- Existing main dispatch, general help/version, CMake and version expectations were
  updated. Benchmark algorithms, write reservations, pinning, cancellation and cleanup
  guarantees remain covered by their existing regression tests.

Only Identify Controller and log IDs 0x01/0x02 can be constructed by the protocol
query builder. The test-boundary substitute checks every CreateFile desired-access
value, creation disposition, IOCTL, property ID, protocol/data type, CNS/log ID,
offset, length and retain-event flag; unexpected operations fail the test. It also
tests access denial without retrying privileges, non-NVMe rejection without protocol
calls, malformed responses without unsafe fallback, disk-number mismatch, oversized
metadata and insufficient error-log capacity.

No replacement ABI types were necessary: the bundled headers expose the required
definitions. `nvme_compat.h` asserts 40-byte protocol data, 48-byte descriptor,
4-byte alignment, query prefix offset 8, data-offset/length fields at 16/20,
retain-event subvalue at 36, property IDs 49/50, protocol 3, data types 1/2, and
4096/512/64-byte wire objects. Authoritative sources and layout decisions are in
[HEALTH.md](HEALTH.md#authoritative-implementation-references).

### Development findings and remediation

1. An initial overly strict device-number check required PartitionNumber=-1. The
   first read-only E/F attempts stopped with local ERROR_INVALID_DATA before SMART
   queries. Microsoft's structure documentation specifies -1 for non-partitionable
   devices; the two whole partitionable disks returned 0. The check now verifies
   returned length, FILE_DEVICE_DISK and requested disk number, while recording the
   partition value. Access stayed 0. Both 0 and -1 have regression coverage.
2. Release optimization warned that formatting between two fields of one object
   could overlap; the analyzer also lost loop-initialization facts for counter limbs.
   Field copying now uses overlap-safe memmove and counter arrays are explicitly
   initialized. A bounded error-entry label buffer was enlarged. The final builds
   and complete static-analysis run are clean; no diagnostic suppression was used.
3. Missing Identify capability values are null, not false/zero measurements. Invalid
   composite temperature prevents a no-warning assessment without stronger reported
   warnings. Unknown critical-warning bits remain raw and are not assigned an
   unsupported PMR meaning. Thermal zero remains ambiguous as specified.

### Exactness and parser verification

Fixtures cover zero, one, values above uint64 range and uint128 maximum, exact
decimal formatting, insufficient output capacity, and multiplication beyond 128 bits:

```text
340282366920938463463374607431768211455 * 512000
= 174224571863520493293247799005065324264960000
```

JSON and CSV are parsed by PowerShell in tests; the large values remain strings.
Fixtures also cover negative Celsius, all warning bits, unknown-version bits,
Percentage Used 255, media versus general error counters, unavailable sensors,
thermal counters, empty error entries, LBA zero, invalid namespace IDs and capability
limits. Malformed descriptor versions/sizes/types, truncated/oversized replies,
offset overflow/misalignment, unaligned base buffers and short payloads are rejected.
The application does not claim a valid error LBA is namespace-range-verified.
After the complete suites, extra uint64-boundary and invalid-namespace/LBA assertions
were added to the existing parser test and passed in both configurations. This was
a test-only addition with zero benchmark writes and no change to executable bytes.

### Live query results without escalation

| Target | OS disk | Model | Firmware | Identify / SMART / Error log |
| --- | ---: | --- | --- | --- |
| E: | 0 | CT2000P2SSD8 | P2CR033 | Available / Available / Available |
| F: | 1 | Sabrent Rocket 4.0 1TB | RKT401.3 | Available / Available / Available |

Both final Release snapshots used controller-scoped adapter protocol queries and
returned no reported critical warnings. Composite temperatures at that snapshot
were 39.85 C and 46.85 C respectively; these are conversions of integer-Kelvin data,
not claims about sensor accuracy. The result is not a proof of complete media health.
The `--all-disks` Release run found two devices without truncation. Direct `--disk 0`
text and `--disk 1 --csv` runs also succeeded, including real CSV parsing.

There were nine live health invocations: two initial locally rejected E/F attempts,
two corrected Debug E/F queries, and five final Release checks (E, F, all-disks,
disk 0 text, disk 1 CSV). All used access 0 and wrote **zero storage-data bytes**.
No final live access-denied/unsupported response was encountered on these two SSDs;
those paths are covered synthetically and remain explicit results on other systems.

### Phase 6 write ledger and executable

| Execution | Reserved benchmark cap | Actual benchmark bytes |
| --- | ---: | ---: |
| Health fixtures / CLI / export tests / live health queries | 0 | 0 |
| Debug complete CTest | 15,876,096 | 15,876,096 |
| Release complete CTest | 15,876,096 | 15,876,096 |
| **Total** | **31,752,192** | **31,752,192** |

The predeclared benchmark-test cap was 64 MiB (67,108,864 bytes), including reruns.
There were no failed benchmark regression reruns. Query reports/build artifacts and
filesystem metadata are excluded from benchmark-data accounting. Health query code
does not perform benchmark initialization. Existing benchmark temporary files were
removed and cleanup verified.

- Historical Phase 6 Release: the then-current `build/mingw-release/diskpulse.exe`, **240,795 bytes**.
- SHA-256: **14585374BA5FCE497F410C3C333E35E626263079C221B9CCAB78BF4BED9F11C8**.
- Direct DLL imports: **KERNEL32.dll**, **msvcrt.dll**. No additional runtime
  dependency was introduced; PE flags retain HIGH_ENTROPY_VA, DYNAMIC_BASE, NX_COMPAT.
- Evidence: `build/phase6-health-evidence/` contains archived full CTest logs,
  final static-analysis output, initial/corrected/final live reports, text/CSV checks,
  PE/import output, source manifest and write ledger. Reports omit serial numbers.

### Remaining health limitations

ATA/SATA SMART attributes/thresholds are deferred. NVMe behind USB/RAID may be hidden
or unsupported. Error logs are bounded to eight records and require valid Identify
capacity; fewer-than-eight-entry controllers are not over-read. Query scope is
explicit and may be device/namespace-selected on fallback. Drivers may block,
reject RAE-capable queries, record commands or wake devices. No privilege fallback,
raw pass-through or configuration-changing command is used to improve coverage.
SMART cannot establish the functionality of every logical sector or physical NAND
block. A no-warning snapshot is not a health warranty or failure-probability estimate.

The following Phase 5 audit is retained as historical evidence; its executable hash
refers to the archived 0.5.0 binary, not the current 0.6.0 Release above.

---

## Phase 5 audit (historical)

Date: 2026-11-30. Audited release: `0.5.0-phase5`, Windows x64, C17.

This is an implementation audit and remediation pass, not an independent security
certification. Passing tests does not establish complete security, production
readiness, power-loss safety, or equivalence to CrystalDiskMark/DiskSpd.
Phase 6 and GUI development were not started.

## Result

Before remediation: **0 critical findings identified, 1 high, 3 medium, 3 low,
and 2 informational observations**. The seven actionable findings/hardening items
were remediated within the threat model in [SECURITY.md](SECURITY.md). Both
informational observations were addressed/documented. No identified actionable
source finding is knowingly left unfixed; the residual risks below remain.

Debug and Release passed **19/19 CTest tests each**, with warnings treated as
errors. Installed GCC static analysis completed without diagnostics. ASan/UBSan
runtime libraries were not available through the installed toolchain's library
lookup; neither was installed or used. Actual benchmark-data writes were
**32,800,768 bytes**, below the predeclared **67,108,864-byte (64 MiB)** cumulative cap.

## Scope and review inventory

Every authored source, header, test, and build configuration was read and reviewed;
previous test success was not treated as proof of correctness. Generated build
trees, IDE state, and the generated PowerShell module-analysis cache were excluded
from the authored-source review. Compiler-generated imports were inspected separately.

| Files | Review focus |
| --- | --- |
| `src/main.c` | Wide CLI entry, output failures, process exit contract |
| `src/benchmark.c`, `include/benchmark.h` | Argument bounds, profile overrides, budget authorization, worker/control lifetime |
| `src/io_engine.c`, `include/io_engine.h` | Directory/name safety, identity checks, exclusive creation, alignment, preparation, synchronous I/O, cleanup |
| `src/io_async.c` | Every submission/completion/error/cancellation path, sample reservation, accounting, memory/handle lifetime |
| `src/statistics.c`, `include/statistics.h` | Nearest rank, units, tick conversion, bounded memory, arithmetic |
| `src/suite.c`, `include/suite.h` | Suite ordering, cumulative writes, skipped/empty results, aggregation and outcomes |
| `src/report.c`, `include/report.h` | Bounded JSON/CSV, escaping, privacy allowlist, output errors |
| `src/disk_info.c`, `include/disk_info.h` | Zero-access metadata handles, descriptor bounds, unsupported topology, device strings |
| `src/utils.c`, `include/utils.h` | Checked arithmetic, PRNG, path syntax, Unicode output |
| `tests/test_alignment.c`, `test_offsets.c`, `test_statistics.c` | Boundary and deterministic numeric oracles |
| `tests/test_cli.c`, `test_io_safety.c`, `test_async.c`, `test_suite.c` | Validation, lifecycle, budget and aggregation contracts |
| `tests/test_device_info.c`, `test_report.c` | Untrusted descriptor bounds, null metadata, serialization and privacy |
| `tests/test_io_smoke.c`, `test_async_smoke.c`, `test_suite_smoke.c` | Owned-file operations, cumulative caps, actual byte accounting, cleanup on failures |
| `tests/test_target_volume.c`, `test_console_cancel.c` | Cross-working-directory targeting, cancellation, process/handle ownership |
| `tests/test_audit_contract.c`, `test_audit_faults.c`, `test_audit_filesystem.c` | New synthetic/fault, stream, directory-sharing and Unicode regressions |
| `tests/smoke.cmake`, `test_exports.ps1`, `test.h` | Test execution scope, stdout/stderr capture, release-active checks, subprocess containment |
| `CMakeLists.txt`, `.gitignore`, `LICENSE`, `README.md` | C17/compiler flags, target separation, dependencies, test opt-in, documented contracts |

The runtime executable does not contain test subprocess launchers or test-only
Win32 substitutes. `test_audit_faults.c` compiles the real IOCP scheduler with
deterministic I/O-boundary substitutes into a separate test executable.

## Findings before remediation and disposition

### A01 — High: attribute-only directory handles did not enforce the intended pin

- **Affected:** `src/io_engine.c`, `lock_directory`.
- **Root cause:** the handle requested only `FILE_READ_ATTRIBUTES`. Attribute-only
  opens do not establish the data-access sharing constraint the code relied on.
- **Impact:** another process could obtain a DELETE-capable directory handle despite
  the apparent deny-delete share mode, undermining the intended ancestor-rename/
  namespace-race protection. `CREATE_NEW` and delete-on-close still prevented an
  ordinary existing-file overwrite/deletion, but placement outside the intended
  directory was not adequately excluded.
- **Evidence:** an isolated, newly created empty Unicode directory allowed a second
  DELETE-capable open with the old pin in both Debug and Release tests. No rename,
  user-file deletion, junction mutation, or benchmark-data write was performed.
- **Remediation:** `dp_open_pinned_directory` now requests `FILE_LIST_DIRECTORY |
  FILE_READ_ATTRIBUTES` with `FILE_SHARE_READ`, retaining reparse-point checks.
- **After:** competing DELETE and FILE_WRITE_DATA opens fail with sharing violations
  in `audit_filesystem`; normal benchmark suites still pass. This validates the
  relevant share-access behavior, not every possible adversarial filesystem race.

### A02 — Medium: permanent completion/wait failures could spin indefinitely

- **Affected:** `src/io_async.c`, `run_queue`; `src/io_engine.c`, `transfer`.
- **Root cause:** unexpected IOCP or preparation-event wait failures retried forever.
  There was no explicit terminal infrastructure-failure recovery path.
- **Impact:** CPU spin/hang, retained resources, no usable failure report. Naively
  breaking the loops would instead risk releasing memory referenced by I/O.
- **Remediation:** cancel submissions and use `GetOverlappedResult` to establish
  kernel completion when the port/event cannot be used. A poisoned session cannot
  start another phase. Fallback retirements are counted separately from dequeued
  IOCP packets. Preparation's OVERLAPPED now has heap lifetime, not stack lifetime.
  If completion cannot be proved, retain the request pool, buffers, and handles
  until process teardown; `drained=false` and cleanup is unverified. Never retry
  permanently failed IOCP waits in a tight loop or free potentially live storage.
- **After:** deterministic port failure, aborted requests, cancellation races,
  device failure, partial completions, allocation failure, and quarantine tests pass.
  The test observes and rejects any attempt to free a simulated live request buffer.

### A03 — Medium: text-output failures could be missed at process exit

- **Affected:** `src/report.c`, `dp_report_print`; `src/utils.c`, `dp_fprint_path`;
  `src/main.c`, help/version; `src/benchmark.c`, confirmation warning.
- **Root cause:** a successful buffered stdio write could be followed by an unchecked
  final flush failure. Wide console writes ignored failure/partial completion and
  selected a process standard handle instead of the supplied stream's handle.
- **Impact:** exit 0 despite a missing/truncated result; misleading automation and
  unreliable safety-path diagnostics, including redirected Unicode output.
- **Remediation:** explicitly flush/check result and help/version output, check the
  pre-run warning, use the stream's native handle, handle partial console output,
  return path-output failures, and refuse preparation if required initial diagnostics
  cannot be written. Final progress-output failure also produces exit 4.
- **After:** a closed anonymous pipe is detected; exact UTF-8 output for a Unicode
  path is verified without filesystem data writes. Output errors may be discovered
  at flush boundaries; they cannot undo already authorized completed I/O.

### A04 — Medium: an empty duration-limited measurement could appear complete

- **Affected:** `src/suite.c`, measurement status and suite aggregation.
- **Root cause:** `DP_STOP_DURATION` alone selected `complete`, even if scheduling
  delay consumed the window before any request completed.
- **Impact:** `complete=true` with no measurement samples, potentially hiding a
  failed/empty benchmark from automation.
- **Remediation:** duration-complete requires metrics, a nonzero sample count and
  positive measured time. Empty duration results become errors; aggregation also
  checks the completed-measurement contract.
- **After:** a deterministic empty result is rejected; normal and intentionally
  budget-limited results remain distinguishable.

### A05 — Low: internal state bounds/arithmetic were not uniformly defended

- **Affected:** `src/statistics.c`, `dp_statistics_percentile/record`;
  `src/suite.c`, `dp_suite_aggregate/execute`; I/O write-completion accounting.
- **Root cause:** percentile sorting checked the global maximum but not the actual
  allocation capacity; aggregation assumed valid result counts/IDs and nonoverflowing
  totals; suite execution dereferenced a null report after rejecting it. Completed
  write-byte counts were added without checking their request/reservation bounds.
- **Impact:** malformed internal/library state could cause out-of-bounds access,
  overflow, invalid totals, or a null dereference. These states were not established
  as reachable from validated CLI input; hence low rather than a claimed remote exploit.
- **Remediation:** enforce allocation/result/group bounds, checked totals and finite
  weighted sums, reject null reports, and centralize reservation-bounded completion
  accounting. Internal APIs still require valid owned pointers and initialized objects.
- **After:** capacity corruption, result-count excess, aggregate integer overflow,
  null report, and oversized completion regressions pass.

### A06 — Low: leading spaces weakened CSV formula hardening

- **Affected:** `src/report.c`, `quoted`.
- **Root cause:** formula-prefix detection examined only the first byte of a text cell.
- **Impact:** spreadsheet consumers that trim leading spaces could interpret a
  device-provided text cell as a formula. JSON is unaffected; spreadsheet behavior
  remains consumer-specific.
- **Remediation:** inspect past leading ASCII spaces and prepend an apostrophe before
  risky text cells. Quoting/escaping and JSON's exact text representation are retained.
- **After:** leading-space CSV and unchanged-JSON regression assertions pass in both
  configurations, along with existing serializer/privacy tests. Treat spreadsheet imports as a separate
  trust boundary; this is not a universal guarantee for all CSV consumers.

### A07 — Low: substituted-drive mappings were not explicitly rejected

- **Affected:** `src/io_engine.c`, `lock_directory`.
- **Root cause:** drive-letter syntax and later volume identity checks did not explicitly
  reject DOS namespace substitution before constructing volume-relative paths.
- **Impact:** mapping semantics could be ambiguous on nonstandard/substituted drives.
  No successful wrong-volume write was demonstrated; this is preventive hardening.
- **Remediation:** read `QueryDosDeviceW` and accept only native HarddiskVolume mappings;
  retain the later GUID, serial and live-mapping checks. No mapping is modified.
- **After:** synthetic substituted/network mappings are rejected, native mappings pass,
  and actual target-volume tests pass. Some otherwise usable custom mappings are now
  deliberately unsupported. No SUBST/mount configuration was changed to test this.

### A08 — Informational: exit 0 did not imply a duration-complete suite

- **Affected:** CLI/report contract in `benchmark.c`, `suite.c`, `report.c`.
- **Observation:** exit 0 for a safely budget-limited run was intentional but easy to
  misuse when callers ignored `complete`/row statuses.
- **Disposition:** preserve compatibility; add `--require-complete` (exit 6 for safe
  incomplete suites) and exported `outcome` (`complete`, `incomplete`, `cancelled`,
  `failed`). Read the contract below. The export integration test verifies exit 6
  without increasing its existing write cap.

### A09 — Informational: static-analyzer path limitations

- **Affected:** `statistics.c` scratch percentile array and `benchmark.c` option-table
  value handling.
- **Observation:** GCC's initial analysis warned about an uninitialized tick element
  and a null option value along paths inconsistent with the checked loop and constant
  option table. A reachable runtime bug was not established for these reports.
- **Disposition:** initialize the scratch array and use an empty default option value
  to make the invariants explicit. No analyzer warning was suppressed. The full
  production analyzer build then completed cleanly.

## Filesystem, privacy, and dependency conclusions

- Production has one data-write file-open site: the generated temporary path,
  `GENERIC_READ | GENERIC_WRITE | DELETE`, share mode 0, **CREATE_NEW**, and
  **FILE_FLAG_DELETE_ON_CLOSE**. There is no overwrite/truncate disposition.
- Physical device and volume metadata handles use access **0** and OPEN_EXISTING.
  Their only operations are bounded metadata DeviceIoControl queries, then close.
  No raw-device ReadFile/WriteFile is present.
- Ancestors are pinned, checked for reparse points, and addressed through a volume
  GUID. File GUID/volume serial/live drive mapping are checked before initialization
  and each phase. Stable handles prevent later drive-letter changes from redirecting
  already opened I/O. The original target can still disappear or fail.
- Production has no DeleteFile, SetEndOfFile, recursive deletion, pathname-based
  benchmark cleanup, application-controlled export-file creation, or shell launch.
  Owned-file truncation and owned-empty-directory removal occur only in test fixtures.
- Cleanup closes the original file object after draining, then checks exact-path
  absence while ancestors remain pinned. ACCESS_DENIED/PATH_NOT_FOUND are not accepted
  as proof of removal. A newly substituted name is never deleted in response.
- Source and final imports contain no application networking/telemetry APIs, process
  launcher, registry writer, service installer, driver installer or privilege enabling.
  Test harnesses do launch controlled test children; they are not linked into DiskPulse.
- JSON/CSV use an explicit field allowlist. User/directory paths, environment variables,
  credentials and physical serial numbers are excluded. The requested volume GUID,
  device model/firmware and drive are intentionally reported. Human progress can
  contain the authorized temporary path and is separate from export stdout.

## Measurement and resource audit

The QPC frequency is positive and stored once; seconds-to-ticks multiplication is
checked. Request latency starts immediately before submission and ends at observed
completion. Async elapsed time includes the stop decision and last tail completion;
the same numerator/denominator include successful late requests. Preparation,
warm-up, buffer setup, phase-boundary flush, sorting and formatting are excluded.
An individual write-through WriteFile's cost remains included.

Nearest rank is `ceil(N*p/100)` (one-based), without interpolation; P0/min and
P100/max are explicit. Sample memory is capped at 1,048,576 uint64 ticks (8 MiB).
Completed samples plus pending requests reserve enough space before issue. Latency
means use compensated summation. MB/s divides by 1,000,000; MiB/s by 1,048,576.
Aggregates include only duration-complete repetitions and use total bytes/time,
operations/time, operation-weighted mean latency, and min/max extrema. Aggregate
percentiles remain unavailable; per-repetition percentiles are not averaged.

Independent synthetic checks include:

- Four 1 MiB operations in 0.5 s: **8 MiB/s, 8.388608 MB/s, 8 IOPS**. Ticks
  `[1,9,3,7]` at 4 Hz give mean **1,250,000 us**, P50 **750,000 us**, and P99
  **2,250,000 us**.
- Two fake 4096-byte requests: elapsed **0.007 s**, latencies **4000/3000 us**,
  mean **3500 us**, nearest-rank P50 **3000 us**, IOPS **2000/7**.
- A fake deadline-tail case: three completions, two after the deadline, actual
  elapsed **1.2 s**. Budget-only and cancellation cases use their actual window.
- Weighted aggregation oracle: 10 operations at mean 100 us plus 90 at 200 us gives
  **190 us**, not the unweighted 150 us; a limited third repetition is excluded.
- Random-offset rejection vectors were independently calculated using BigInt
  arithmetic. For bound `2^63+1`, seven of the first twelve candidates are rejected.
  Rejecting values below `2^64 mod bound` leaves an exact multiple of the bound, so
  modulo reduction introduces no range bias. This does not make SplitMix64 a
  cryptographic generator or guarantee a short sample's empirical uniformity.

CLI file/block/duration/repetition limits bound ordinary arithmetic. Request buffers
are non-overlapping aligned slices; padded strides are capped at 256 MiB plus less
than one alignment unit. Metadata, 8 MiB statistics, and the 1 MiB export buffer
are separately bounded. Suite output is at most 80 individual records. Geometry
and allocation failure cause a failure, not a buffered-I/O fallback. Free-space
checks preserve max(1 GiB, ceil(5% of capacity)) plus the remaining cluster-rounded
file allocation, but cannot reserve that space against unrelated processes.

## Exit-code contract

| Code | Meaning |
| ---: | --- |
| 0 | Safe execution, or help/version; a benchmark can be intentionally incomplete unless strict mode is selected |
| 2 | Invalid CLI/configuration |
| 3 | Unsupported suite configuration, before file creation |
| 4 | Setup/I/O/accounting/output/cleanup failure |
| 5 | Write confirmation absent; no benchmark file created |
| 6 | `--require-complete`: safe but intentionally incomplete budget/sample-limited suite |
| 130 | Cancellation |

Automation should use `--require-complete` plus `outcome`, `complete`, row status,
and cleanup flags. A failed output channel may prevent a complete report; rely on
the process exit status as well. No valid report is promised for an unparseable CLI,
missing confirmation, forced termination or a fatal runtime failure.

## Verification and artifact evidence

- Debug: **19/19 passed**; Release: **19/19 passed**; warnings as errors.
- After those full suites, the CSV leading-space assertions were added to the
  existing report unit test and passed in both configurations with zero benchmark
  writes. Production executable bytes were unchanged by this test-only addition.
- Production GCC **15.2.0 `-fanalyzer`** build: clean, including `main.c`; no warning
  suppressions. CMake **4.4.2**, existing bundled Ninja/MinGW; no installation or PATH change.
- ASan/UBSan lookup returned the unresolved names `libasan.a` and `libubsan.a`.
  No supported runtime was located, so no sanitizer result is claimed.
- New fault tests use the real production scheduler with test-only native-call
  substitutes. They cover immediate/pending/rejected submissions, reverse completions,
  partial transfers, device removal, failed port waits, successful cancellation,
  ERROR_NOT_FOUND cancellation races, allocation failures, and unprovable completion.
- Native regressions cover directory sharing and Unicode paths, real EOF/short reads,
  QD1-32, cumulative suite writes, CSV/JSON parsing, actual Ctrl+C and verified cleanup.
- Evidence is retained under [build/audit-results-20261130](build/audit-results-20261130):
  `debug-ctest.log`, `release-ctest.log`, `static-analysis.log`, `release-pe.txt`,
  `release-imports.txt`, `source-manifest.sha256`, `standalone-report.json`, and
  `standalone-stderr.log`. Build artifacts are ignored by Git; copy them when handing
  the review package to another machine.

### Release executable

- Archived Phase 5 copy: `build/audit-results-20261130/standalone/diskpulse.exe`
- Size: **196,947 bytes**
- SHA-256: **FECAF9E042F2F049FFD8C0E8256DC8EEFDE65EE2A4DE8B02B0B775181A74C458**
- Direct imported DLLs: **KERNEL32.dll**, **msvcrt.dll** (Windows components).
- No libgcc/libstdc++/libwinpthread, CLion DLL, Winsock/WinHTTP, or external runtime
  DLL import was observed. No dynamic LoadLibrary/GetProcAddress import was observed.
- PE flags include **HIGH_ENTROPY_VA**, **DYNAMIC_BASE**, and **NX_COMPAT**. This
  MinGW build is not claimed to have MSVC CFG or sanitizer instrumentation.
- An identical executable-only copy ran from `build/audit-results-20261130/standalone`,
  with PATH unchanged and no adjacent DLLs. It printed the version and completed a
  1 MiB-capped read benchmark with exit 0, `outcome=complete`, and verified cleanup.
  This establishes independence from CLion-specific runtime files on this machine;
  it is not a clean-VM compatibility matrix or an uninstall test.

### Actual Phase 5 benchmark-write ledger

Predeclared cumulative cap: **67,108,864 bytes**. Before each native suite/run, its
maximum was reserved against that cap. No rerun could exceed the remaining allowance.

| Execution | Reserved maximum | Actual completed benchmark bytes |
| --- | ---: | ---: |
| Zero-data filesystem/contract/fault regressions and static analysis | 0 | 0 |
| Debug full CTest | 15,876,096 | 15,876,096 |
| Release full CTest | 15,876,096 | 15,876,096 |
| Executable-only Release read verification | 1,048,576 | 1,048,576 |
| **Total** | **32,800,768** | **32,800,768** |

Each full suite: suite smoke 3,166,208; export tests 2,105,344; async smoke 5,341,184;
synchronous smoke 4,214,784; console cancellation 1,048,576; target/security fixtures
zero benchmark-data bytes. Synthetic I/O accounting numbers are not physical writes.
Counts exclude source/build/report/log writes, filesystem metadata, and SSD write
amplification, which cannot be exactly measured through WriteFile completion counts.
All owned benchmark files were removed. There were no failing native storage reruns.

## Residual risks and unresolved verification limits

1. A nonresponsive driver can still stall a real request or GetOverlappedResult.
   Time limits govern submissions; they cannot authorize freeing live memory.
   Unprovable completion intentionally retains memory/handles until process exit,
   reports failure, and cannot promise application-level verified cleanup.
2. Kernel/filesystem/filter drivers, administrators, direct process-memory attackers,
   hardware faults, forced power loss and hostile firmware are outside this model.
   Share locks and identity checks depend on correct OS enforcement. Privileged
   tampering and every possible reparse/namespace race were not exhaustively tested.
3. ACL, free-space, device-availability and namespace changes can cause safe failures
   between checks. Stable file handles do not redirect to replacement volumes, but
   disappearance may make cleanup verification impossible. A same-name replacement
   after deletion can produce a conservative cleanup failure and is never removed.
4. The private completion port relies on Windows' one-notification-per-accepted-I/O
   contract. State/pointer checks reject detectable duplicates; they do not authenticate
   arbitrary malicious packets injected by an in-process attacker.
5. Cache state, shared-device activity, repeated deterministic data, working-set size,
   request alignment policy and IOCP observation delay influence results. Software
   outstanding depth includes completed-but-not-yet-dequeued packets; it is not a
   measured physical controller queue depth. No cross-tool equivalence is claimed.
6. Unicode fixture paths were tested, but there is no exhaustive Unicode-confusable/
   bidi test. Explicit long directories over 240 characters are rejected. Custom/
   substituted mappings and unlistable directories are intentionally unsupported.
7. No live device removal, hardware partial-write fault, low-memory system pressure,
   destructive power-loss test, clean Windows VM, MSVC build, or sanitizer execution
   was performed. Those cases are modeled where practical, not falsely claimed as
   validated hardware behavior. Optional device metadata may be unavailable.

## External-review readiness

The codebase is ready to hand to an independent external reviewer with the source
manifest, artifact hash, regression tests and evidence above. Priorities are the
native directory-share assumptions across filesystems, completion recovery/quarantine,
driver/device-removal behavior, and independent timing comparisons under controlled
cache/working-set conditions. This is a review-ready candidate, **not a declaration
of complete security or production readiness**.
