# Phase 5 audit (historical)

[Audit index](README.md) · [Development history](../development-history.md)

> Historical record for Phase 5. File names, line numbers, build paths and validation
> results refer to the reviewed snapshot. See the [current guides](../README.md) for usage.

Date: 2026-11-30. Audited release: `0.5.0-phase5`, Windows x64, C17.

This is an implementation audit and remediation pass, not an independent security
certification. Passing tests does not establish complete security, production
readiness, power-loss safety, or equivalence to CrystalDiskMark/DiskSpd.
Phase 6 and GUI development were not started.

## Result

Before remediation: **0 critical findings identified, 1 high, 3 medium, 3 low,
and 2 informational observations**. The seven actionable findings/hardening items
were remediated within the threat model in [security model](../../SECURITY.md). Both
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
- Local evidence under `build/audit-results-20261130/` includes the following files.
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
