# DiskPulse security model

## Phase 8 owned-file verification boundary

`--verify` dispatches independently and rejects raw-disk selectors, scan/health/
benchmark options, missing size/budget, insufficient plans and overflowing values.
`--confirm-write` is required before creation. The target must be fixed/local NTFS,
exactly one extent on one verified native NVMe device. The directory is the explicitly
selected drive root or an explicitly chosen safe existing directory on that volume.
There is no other-drive fallback or automatic elevation.

The engine receives an owned-file backend, never raw storage handles. Its write
factory uses only a generated name with CREATE_NEW, NO_BUFFERING, OPEN_REPARSE_POINT
and DELETE_ON_CLOSE. It reuses ancestor pins, drive/volume checks, free-space reserve
and alignment validation. Full file IDs, expected length, regular-file attributes,
single link and target volume are checked before data transfers and around reopening.
No existing user file is opened for writes, no raw writes or modifying storage IOCTLs
are added, and no sparse/preallocation shortcut is used.

The initial file object grants read/write/delete access and shares READ only. A
GENERIC_READ-only DuplicateHandle guard retains that same original object and its
deny-write/delete sharing. After flush and validation, the write handle is closed;
ReOpenFile on the guard creates a new GENERIC_READ/NO_BUFFERING handle. Its full
sharing mask coexists with the original object's recorded accesses; the guard still
denies competing write/delete opens. No write-capable data handle remains in the
verification-read phase. Benchmark sharing-0 behavior is unchanged. Exact access
masks, the local NTFS guard probe and source call sites are documented in
[INTEGRITY.md](INTEGRITY.md) and [AUDIT.md](AUDIT.md).

The native backend has its own readiness, phase, authorized-range and sequential-
write gates, plus a single-use check for the engine's cumulative write reservation.
Ignoring a failed open, reusing a reservation or writing after the read transition
cannot issue a native data call. Reservations cover full requests and are never
refunded for failures/partials/cancellation. Planned scope is checked before creation;
no write retry or automatic extra pass exists. Diagnostics perform bounded reads
only and cannot turn a mismatch into success. Counts, samples and memory are bounded.

Cleanup closes only acquired handles; deletion is attached to the original created
object. Exact-path FILE_NOT_FOUND is required while ancestor pins are held. No
DeleteFile or broad cleanup is used. Failed cleanup retains a historical volume-GUID
owned path for diagnosis, not authorization to delete a later replacement at that
name. Buffers are scrubbed after use. Ctrl+C stops new requests, requests synchronous
cancellation and joins the worker; no active I/O buffer is force-freed.

Residual limits include trusted NTFS/driver handle semantics, hostile privileged
namespace changes, other readers delaying deletion, metadata/hard-link races, OS
paging/dumps, driver liveness and power loss. File verification cannot attest every
physical NAND cell, isolate the faulty hardware component or prove power-loss
persistence. Generated data is non-cryptographic. No secure deletion, keep-file or
power-cycle verification feature is provided. Independent review remains necessary.

## Phase 7.2 scope and scan protections

The scan bus policy is now strictly **BusTypeNvme only**. Benchmark and standalone
health behavior is preserved. A private native reader caches the validated authorized
start and exclusive end as well as physical capacity. Every read independently
checks both bounds, alignment and readiness before SetFilePointerEx or ReadFile.
Overflow-safe subtraction prevents a wrapped end from authorizing an extra read;
caller option changes cannot widen a previously opened reader's range.

The default consecutive-initial-read-error breaker is 16 (configurable 1..1024).
Only a successful initial read resets it; retry/subdivision success cannot hide a
run of initial failures. At the threshold the current region is classified and
remaining initial regions stay unscanned. Existing recovery-request caps remain.
Rate limiting prepays each initial/retry/subdivision request, including first and
last, using integer QPC deadlines. Long calls cannot accumulate multi-request burst
credit. Timing rounds conservatively; this limits admission, not instantaneous
hardware bandwidth.

Temperature monitoring is explicitly opted into, bounded to a 30..85 C limit and
1..300 second poll interval. Polls use an additional access-0 OPEN_EXISTING handle
to the verified disk and request only controller SMART log 0x02 with retained events.
Number/model/firmware checks bind the query to the scan target; the raw handle's
number/capacity/mapping are verified around it. No Identify/Error log is polled,
no namespace retry occurs, and no thermal controller setting is altered. Threshold
or unavailable/invalid/unverifiable monitoring stops further data reads. Raw-handle
and temperature-handle closure outcomes remain separate and checked.

These protections rely on truthful driver/sensor data and returning synchronous
calls. Blocked reads, health queries, output or scheduling can delay temperature
checks/cancellation; neither is a hard real-time guarantee. NVMe bus reporting
does not cryptographically attest physical hardware. Queries can wake/log activity
or add overhead. Data Units Read/Written comparisons preserve exact 128-bit strings
and never attribute a controller-wide change exclusively to the scan. Raw bytes
are still scrubbed and never exported. See [SCAN.md](SCAN.md) for precise stop,
coverage, pacing and monitoring semantics and [AUDIT.md](AUDIT.md) for each finding.

## Phase 7.1 identity and lifetime corrections

Requested target, constructed/attempted path, resolved disk and verified disk are
separate observations. Unknown identity is null/unknown, never an inferred disk 0.
A handle-number mismatch cannot become verified identity. Failure before open
records no acquired handle; partial initialization and normal closure share checked
cleanup. No-open, all-closed, failed and unknown states are explicit, with counts
and a separate close error. This scan ledger concerns the raw scan handle only.
Health, metadata and control-thread close failures are also propagated. A failed
close is not blindly retried or falsely marked successful; process teardown remains
the eventual OS resource boundary. A private read gate stays closed until identity,
geometry, range and topology checks pass and is disabled on failed re-verification.

The corrective audit traced every raw access call and added substituted Win32 tests
for denied opens, resolution/mismatch, partial initialization and close failure.
No raw-data write path, alternate target, access-rights retry or elevation was found
or added. See [AUDIT.md](AUDIT.md) for file/function/line inventory and limitations.

NVMe SMART's same-handle namespace query retry now requires valid Identify advertising
namespace SMART and an unsupported-interface error. Invalid commands, access failures
and malformed replies are not retried at another scope. RAE remains set for log reads;
no event-clearing fallback is allowed. Read-only requests can still be rejected or
recorded by firmware, so an unchanged SMART/error counter is not guaranteed. The
owner's observed error-count increase remains unattributed; no live queries were
issued to investigate it. The audit did not validate elevated/raw-driver behavior.

## Phase 7 read-only scan boundary

`--scan` dispatches independently before health/benchmark parsing. It rejects
mixed modes and requires one target, an explicit length or full-scope request,
and `--confirm-scan`. No benchmark file or benchmark initialization is reachable.
The private raw-handle module opens only `GENERIC_READ`, `OPEN_EXISTING`,
`FILE_FLAG_NO_BUFFERING`. It contains no write operation or storage-modifying IOCTL.
Read/write sharing permits normal Windows activity; it grants no write access to
DiskPulse. No lock, dismount, extended-DASD boundary bypass, self-test, repair,
remap, format, erase, sanitize, privilege retry or elevation is attempted.

Query allowlist: device number, length, alignment, device descriptor and volume
extents. Drive mappings resolve to native volume GUIDs; exactly one extent is
required. Disk number, capacity, extent and volume mapping are verified before
reads and checked again after. Every bus except native NVMe, and unavailable
geometry/topology, fail closed. The NVMe-only policy and its driver limits
are specified in [SCAN.md](SCAN.md). Descriptor sizes, aligned ranges, 64-bit
arithmetic and every callback's capacity bounds are checked. No raw HANDLE is
exposed through the engine's narrow read-only backend.

One synchronous QD1 worker owns the buffer and handle. The control thread requests
CancelSynchronousIo and waits for the worker; it never force-closes a live request.
Cancellation can be delayed by a blocked driver, including an optional health
query. Read buffers are cleared after calls and before release, never exported.
Paging/kernel buffers/crash dumps remain outside the application's privacy control.
Scan output includes only selected identity/scope, ranges, timings/errors, bounded
maps and health fields; no raw sector contents or device serials are emitted.

Only complete successful reads verify unique bytes. Retry/subdivision accounting
cannot exceed the global extra-request cap or double count coverage. Errors do not
automatically mean media damage. Memory is bounded independently of target size.
Fixed event caps/drop counters and approximate percentile precision are explicit.
Exit 0 means range readability at that time, not data correctness or media health.

Residual risks: scans can load/wake/heat a device and interfere with other work;
live filesystems are not frozen; firmware/FTL/caches/TRIM and other activity affect
observations. Read-only commands may alter device-internal accounting/cache state.
A stable handle prevents normal namespace redirection but cannot defeat malicious
drivers/admins or prove absence of aggregation hidden behind an allowed bus.
Identity is not cryptographic and same-number/capacity replacements are not fully
detectable. Real raw-driver behavior was not exercised in automated validation.
Mocks validate application policy, not every driver's enforcement of that policy.
Windows may require administrator rights for raw reads; access denial exits safely.

No application storage writes occur in scan mode. The existing benchmark tests
still create their own bounded temporary files; their separate write ledger is in
[AUDIT.md](AUDIT.md). [SCAN.md](SCAN.md) documents selection, coverage, cancellation,
privileges and why a logical scan cannot certify every physical NAND cell.

## Phase 6 health-mode boundary

`--health` is dispatched before benchmark parsing. It requires one drive/disk/all-disk
selector, rejects every benchmark option (including write confirmation), and cannot
initialize or execute a benchmark. Its device handles always use desired access 0
and OPEN_EXISTING. No access-rights retry, elevation, driver/service installation,
raw disk data I/O, scan or self-test exists in this path.

The explicit query allowlist is device metadata, device number, volume extents,
NVMe Identify Controller, SMART log 0x02 and bounded Error Information log 0x01.
Log requests ask to retain asynchronous events. No generic pass-through, firmware,
Format, Sanitize, Secure Erase, Get/Set Features or ATA SMART-enable operation is
allowed. ATA/SATA/bridge health backends are deliberately unsupported rather than
obtained through less restricted commands. Drivers can still record queries or
wake devices; read-only diagnostics cannot freeze all internal device state.

Protocol responses are untrusted: ABI, returned lengths, descriptor sizes/versions,
protocol/type/identifier, aligned offsets and payload bounds are checked. Parsing
uses byte loads and aligned local copies. Counters use portable multiword arithmetic;
large JSON values are strings. Raw Identify responses necessarily contain a serial
number, which is not extracted/exported; temporary Identify buffers are cleared.
No raw response dump or unrelated device/user environment data is exported.

Health exit 0 means SMART query success, not a healthy-device certification. Exit 6
means incomplete/unsupported health acquisition. Assessment reasons and field
availability must be inspected separately. SMART cannot prove every logical sector
or physical NAND block is functional. See [HEALTH.md](HEALTH.md) for scope, formulas,
rules, privilege/driver limits and the documented query ABI.

The remainder of this document describes the preserved benchmark safety model.

DiskPulse is a Windows x64 C17 storage benchmark. Its primary security objective is
to limit intentional file writes to a newly created, owned benchmark file while
keeping request memory alive until the OS has finished using it. See [AUDIT.md](AUDIT.md)
for the Phase 5 findings, evidence and limits. No security certification is implied.

## Trusted components and threat model

Trust is placed in the running executable/toolchain, Windows kernel, filesystem and
storage drivers, and their documented handle/completion contracts. Arguments and
device descriptors are validated; normal errors, cancellation and conflicting local
filesystem activity are expected. No network input is accepted.

The application cannot defend against an administrator/kernel driver bypassing
sharing or identity checks, arbitrary code executing inside its process, broken
firmware, or power loss. It does not claim physical-media isolation from other
applications, physical NAND write accounting, cryptographic randomness, or protection
against user-directed shell redirection overwriting files before the program starts.

## Filesystem rules

- Only the generated temporary path is opened for benchmark data writes, using
  `CREATE_NEW`, sharing 0, and `FILE_FLAG_DELETE_ON_CLOSE`. Existing names are never
  overwritten or truncated. Collisions are retried with a new name.
- Directory components are opened with list/read-attributes access and deny-write/
  deny-delete sharing. Attribute-only handles are not sufficient pins. Reparse
  points/junctions/directory mount points are rejected.
- The selected native drive is resolved to a volume GUID. The actual file's GUID
  and volume serial and the current drive mapping are checked before preparation
  and every phase. Substituted/custom non-HarddiskVolume mappings fail closed.
- Directory syntax rejects UNC/raw-device arguments, alternate streams, dot segments,
  trailing dots/spaces and control characters. Explicit directories must be on the
  selected drive and at most 240 characters. There is no other-volume/root fallback.
- Benchmark/health raw volume/physical-device metadata handles request **access 0**,
  with OPEN_EXISTING. They perform bounded metadata queries, never raw data writes
  or reads. The separate Phase 7 scan module requests GENERIC_READ as described above.
- Compressed, encrypted, sparse, reparse and multiply linked test files are rejected.
  Unsupported geometry fails rather than silently using buffered I/O.
- Cleanup closes the exact owned file object, not a name looked up later. No production
  DeleteFile, truncation, recursive delete, or wildcard cleanup exists. Verification
  requires exact-path FILE_NOT_FOUND while ancestor pins remain open. Verification
  failure never triggers deletion of a replacement/unrelated file.

Stable handles prevent an ordinary later drive-letter reassignment from redirecting
I/O, but device removal or privileged namespace changes can still cause failure.
Share restrictions may reject otherwise writable folders with conflicting handles
or insufficient directory-list permission. ACL/free-space checks are snapshots,
not reservations against unrelated processes.

## I/O ownership and limits

T1 owns scheduling, write reservation and statistics. Each asynchronous slot has an
independent aligned buffer range and OVERLAPPED. Immediate success still requires
its IOCP packet; pending requests retain storage. Failed/partial completions are
retired exactly once and excluded from successful-operation latency statistics.

Every write reserves a whole block before submission. Preparation, warm-up, profiles
and repetitions share the cap. Failed reservations issue no writes; failed/partial
requests are not refunded. Completed bytes cannot exceed request/reservation bounds.
Free-space checks require the remaining file plus max(1 GiB, 5% of volume capacity),
rounded conservatively. Read-only measurements still initialize the entire file.

Ctrl+C stops submissions, requests cancellation, and drains. Cancellation is a
request, not proof of completion. Permanent completion-port failure uses direct
kernel-result recovery and poisons the session. If completion remains unprovable,
the request storage and handles are quarantined until process teardown instead of
being freed. Failure reports can therefore say cleanup is unverified. A stuck driver
can prevent timely termination; no unsafe forced free or worker termination is used.

Normal limits include 128 requests at T1, 256 MiB of padded request strides plus
small leading alignment padding, 8 MiB of latency samples, 1 MiB export serialization,
80 result records, and bounded device descriptors/topology. Arithmetic and capacity
guards supplement the CLI bounds. Internal APIs still require valid owned pointers
and initialized objects; DiskPulse is not an untrusted in-process plugin sandbox.

## Output, privacy and dependencies

The executable makes no application network connections, launches no external
processes, installs no services/drivers, writes no registry settings, and does not
request administrator elevation. Controlled subprocesses and fixture mutation are
test-harness activities, not features linked into DiskPulse.

CSV/JSON go to stdout only. DiskPulse never creates an export destination or supplies
an overwrite option. Use a no-clobber shell sink when saving. Progress is stderr in
export mode; do not combine it with the machine-readable stream. Output/flush errors
produce failures but cannot undo already completed authorized benchmark writes.

Exports include only benchmark/scan/verification parameters/results and requested device/volume
metadata. They omit usernames, arbitrary environment data, credentials, directory/
temporary paths on success and physical serial numbers. Verification cleanup failures
may include the relevant original owned path to allow diagnosis. Human progress contains the selected
temporary path. Device strings are bounded/sanitized; CSV protects leading formula
prefixes, including after ASCII spaces, but spreadsheet import behavior is a separate
consumer trust boundary. JSON preserves escaped text without spreadsheet semantics.

The audited Release directly imports only Windows `KERNEL32.dll` and `msvcrt.dll`.
Compiler runtime support needed by this build is statically linked; no CLion DLL or
downloaded runtime is required. See AUDIT.md for the exact artifact hash and the
executable-only-copy test, rather than assuming all future builds are identical.

## Automation and reporting issues

Legacy exit 0 means safe completion and may include budget/sample-limited results.
Use `--require-complete` to get exit 6 for intentional incompleteness, and inspect
`outcome`, `complete`, row statuses and cleanup verification. Exit 130 indicates
cancellation; 4 indicates I/O/setup/accounting/output/cleanup failure. Failure of
the output channel may prevent a valid report. Help/version never run a benchmark.

When submitting a security/correctness report to the project owner, provide version,
executable SHA-256, minimal arguments, expected/observed status and relevant sanitized
logs. Remove personal paths and identifiers you do not want shared. Do not attach
credentials or unrelated files. Do not reproduce a suspected issue with raw-device
writes, user-file destruction, power interruption or a large write workload.

Independent external review is encouraged. Passing the included tests is neither
a complete threat assessment nor a production-readiness guarantee.
