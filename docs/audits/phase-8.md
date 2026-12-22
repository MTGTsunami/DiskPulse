# Phase 8 internal audit - owned-file data integrity

[Audit index](README.md) · [Development history](../development-history.md)

> Historical record for Phase 8. File names, line numbers, build paths and validation
> results refer to the reviewed snapshot. See the [current guides](../README.md) for usage.

Version **0.8.0-phase8** adds independent verification of newly created temporary
files. All 32 prior CTests are preserved. Debug/Release passed the complete **41/41
tests** with warnings as errors. A final native-readiness defense was then validated
by **35/35 focused tests in each build**, including the owned-file integrations;
additional test-only timing/mismatch assertions passed with zero data writes.
GCC static analysis completed cleanly and the final native change was reanalyzed.
No installation, PATH/security change, elevation or raw scan was performed.

## Scope and implementation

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
known-answer vectors and exact result/exit semantics are in the [verification guide](../integrity.md).

## Security-sensitive call-site inventory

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

## Reopen model and validation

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

## Findings and remediation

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

## Test coverage and remaining limits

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

## Actual cumulative Phase 8 write ledger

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

## Release, archive and Phase 9 deferral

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
