# Phase 6 addendum — native health diagnostics

[Audit index](README.md) · [Development history](../development-history.md)

> Historical record for Phase 6. File names, line numbers, build paths and validation
> results refer to the reviewed snapshot. See the [current guides](../README.md) for usage.

Phase 6 (`0.6.0-phase6`, validated 2026-11-30; documentation finalized 2026-12-01) preserves the benchmark hardening and all 19
existing tests from [Phase 5](phase-5.md). It adds a separate query-only mode, four C test targets and
a synthetic JSON/CSV integration test. **Debug and Release passed 24/24 tests**;
the installed GCC static-analysis build completed with warnings as errors and no
diagnostics. No warning was disabled, dependency installed, PATH/configuration
changed, privilege escalation requested, surface scan/self-test started, or GUI built.
At completion of Phase 6, Phases 7 and 8 remained unstarted; see the later [Phase 7 audit](phase-7.md).

## New source and safety review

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
[health references](../health.md#authoritative-implementation-references).

## Development findings and remediation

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

## Exactness and parser verification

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

## Live query results without escalation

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

## Phase 6 write ledger and executable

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

## Remaining health limitations

ATA/SATA SMART attributes/thresholds are deferred. NVMe behind USB/RAID may be hidden
or unsupported. Error logs are bounded to eight records and require valid Identify
capacity; fewer-than-eight-entry controllers are not over-read. Query scope is
explicit and may be device/namespace-selected on fallback. Drivers may block,
reject RAE-capable queries, record commands or wake devices. No privilege fallback,
raw pass-through or configuration-changing command is used to improve coverage.
SMART cannot establish the functionality of every logical sector or physical NAND
block. A no-warning snapshot is not a health warranty or failure-probability estimate.
