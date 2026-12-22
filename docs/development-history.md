# Development history

[Documentation](README.md) · [Changelog](../CHANGELOG.md) · [Audit records](audits/README.md)

DiskPulse began as a Windows storage benchmark. Measuring speed, reading a
controller's counters, testing logical readability and checking known data ask
different questions. As each capability arrived, the project kept its target
selection, data access and success criteria explicit. See the [architecture
guide](architecture.md) for how those boundaries work in the current code.

## Phases 1 to 4

The original goal was an independent Windows 11 x64 benchmark that would
explain latency as well as throughput. Development started with a CLI so
the team could validate file ownership, timing and write limits before
adding a user interface. The synchronous engine provided a reference for
the later asynchronous implementation.

### Phase 1

**C17 foundation, CLI and statistics**

The first build established the CMake project, strict argument validation,
write-budget configuration, alignment and offset helpers, and bounded exact
percentile calculations. Unit tests and a CLI smoke test exercised these
pieces while benchmark execution remained disabled.

The original plan called for MSVC. The development machine had CLion's
MinGW-w64 GCC, CMake, CTest and Ninja available, so the project adopted
that toolchain for subsequent work. MSVC validation remained open.

### Phase 2

**Synchronous file I/O at queue depth one**

One worker issued sequential and random reads and writes through aligned,
unbuffered Win32 file I/O. Optional write-through and high-resolution
`QueryPerformanceCounter` timing made it possible to measure latency
alongside throughput and IOPS. The engine checked free space, charged full
file initialization against the write budget and waited for an active
synchronous request to return before cleanup.

Two manual checks demonstrated the difference between a time limit and
a write limit. A sequential read completed its one-second measurement after
1 MiB of preparation writes. A random write-through run spent 1 MiB on
preparation and the remaining 1 MiB on 256 writes of 4 KiB each. Both runs
reported closing the owned file handle. The question of where the file had
actually been created led to stronger target and cleanup checks in Phase 3.

### Phase 3

**Overlapped I/O and completion tracking**

The benchmark began reporting its temporary path and creation policy,
verifying that the file belonged to the selected volume and checking that
the file disappeared after close. The new `io_async.c` engine paired each
outstanding request with its own aligned buffer and `OVERLAPPED` structure.
A single worker reserved write bytes before submission and drained accepted
requests before releasing their resources. The synchronous reference
remained available through `--sync`.

Tests covered queue depths 1 through 32, partial reads, cancellation and
comparisons with the synchronous engine. In a manual QD8 sequential read,
all 2,221 requests completed, including eight observed after the submission
deadline. A QD32 random write-through run completed 256 requests within
the 2 MiB budget including preparation. Both runs reported a drained queue
and verified deletion. Each invocation still ran one profile with text output.

### Phase 4

**0.4.0 · Benchmark suites, device metadata and exports**

`suite.c` and `report.c` added all-profile runs, repetitions, summary tables
and JSON/CSV output. The four standard profiles shared one cumulative write
budget. Read-only metadata queries identified the device where supported.
Aggregates included duration-complete repetitions and kept percentiles
separate for each repetition. Structured output went to stdout and progress
to stderr.

The manual check summary records eight completed read measurements across
four profiles and two repetitions, with 8 MiB of preparation writes. A
separate 2 MiB write budget left the first profile at `incomplete_budget`
and the other three at `skipped_budget`. The process still returned zero.
This prompted the [Phase 5 review](audits/phase-5.md#exit-code-contract)
of completion semantics and the addition of `--require-complete`.

A separate console report identifies the build as `0.4.0-phase4`. All four
read profiles completed on a Sabrent Rocket 4.0 1TB with a 64 MiB test file,
one second of warm-up and five seconds of measurement per profile. The run
reported 64 MiB of preparation writes and verified cleanup.

### Early validation records

The following figures come from the original phase completion reports.
Both build configurations treated warnings as errors. The write counts
cover the reported development tests and exclude the manual examples above.

| Phase | Debug CTest | Release CTest | Reported test-data writes | Scope |
| --- | ---: | ---: | ---: | --- |
| 1 | 5/5 | 5/5 | 0 bytes | Benchmark execution disabled |
| 2 | 8/8 | 8/8 | 16,838,656 bytes | Integration runs including reruns |
| 3 | 11/11 | 11/11 | 37,076,992 bytes | Includes the preceding safety checks |
| 4 | 16/16 | 16/16 | 39,129,088 bytes | Integration runs including reruns |

The early records include implementation summaries and selected console
output. Some Phase 4 attachments survive only as summaries. Exact completion
dates, build fingerprints and the Phase 1–3 version strings remain unverified.
The first [archived audit](audits/phase-5.md#scope-and-review-inventory)
provides a later inventory of these components.

## Phase 5

**0.5.0 · Benchmark safety and measurement review**

The review found that attribute-only directory handles could leave a path
open to replacement. The benchmark began holding directory-list handles
through cleanup and rejecting substituted drive mappings. A separate failure
path could spin after a permanent completion-port error. Recovery now checks
the underlying requests directly and retains resources when completion cannot
be established.

The review also distinguished safe execution from a complete measurement.
Scripts can request strict completion with `--require-complete`. The
[Phase 5 record](audits/phase-5.md) covers all nine findings and observations,
including output errors, CSV escaping and arithmetic limits.

## Phase 6

**0.6.0 · Query-only NVMe health**

A separate dispatch path made it possible to inspect a controller without
creating a benchmark file. Windows property queries supply Identify, SMART
and a bounded error log. Exact decimal counters and explicit availability
states preserve the difference between zero, unsupported and missing values.

The [Phase 6 audit](audits/phase-6.md#live-query-results-without-escalation)
records live queries on two drives and the limits of the driver interface.

## Phase 7

**0.7.0 · Read-only logical scanning**

A device can report no SMART warnings while a particular read still fails.
The scanner introduced QD1 reads within an explicitly selected range, latency
histograms and a coverage map. A separate backend keeps raw handles out of
the benchmark write path. Retry and subdivision statistics distinguish
transferred bytes from unique coverage. The [initial scan review](audits/phase-7.md)
used substituted raw calls.

## Phase 7.1

**0.7.1 · Identity after failed opens**

Windows denied a request for disk 1 before any data read. The old report
showed disk 0 and left cleanup ambiguous. The fix separated requested,
attempted, resolved and verified identity, and distinguished an unopened
handle from a failed close. The same review tightened namespace SMART retries
and exposed both raw ELPE and decoded log capacity.

The observed controller error count rose from 760 to 768. The [investigation](audits/phase-7.1.md#nvme-error-log-investigation)
could not attribute the increase to an issuing application.

## Phase 7.2

**0.7.2 · Scan hardening**

Six review findings led to a native-NVMe-only scan policy, independent range
checks in the reader, exact SMART data-unit comparisons, optional thermal
monitoring, a consecutive initial-error limit and prepaid rate limiting.
Prepayment covers the first and last requests as well as recovery reads.
The [remediation record](audits/phase-7.2.md) identifies the tests and limits
of mock validation.

## Phase 7.3

**Owner-reported hardware validation**

The owner reported successful scans at 64 MiB, 1 GiB, 16 GiB and full-device
scope on a Sabrent Rocket 4.0 1TB native NVMe SSD. These observations describe
one device and were supplied before the Phase 8 review.

| Full-device observation | Reported value |
| --- | ---: |
| Range | 1,000,204,886,016 bytes |
| Read requests | 238,468 |
| Read errors | 0 |
| Unreadable, unverified and unscanned bytes | 0 in each category |
| Requests over 10 ms | 0 |
| Maximum observed latency | 5.022600 ms |
| Successful temperature polls | 745 of 745 |
| Maximum monitored temperature | 51.85 °C |
| Application storage-data writes | 0 |
| SMART Data Units Written and Media/Data Integrity Errors | Unchanged |
| Raw handle cleanup | Successful |

The full logical range was readable at that time. The scan had no expected
payload against which to check the returned bytes. No separate 0.7.3 binary
or audit is implied by this validation milestone.

## Phase 8

**0.8.0 · Owned-file data integrity**

Verification introduced known data for comparison. Each pass writes a new
file within an explicit cumulative budget, flushes it and reopens the same
file read-only. A retained handle protects identity across the transition.
The pattern depends on the seed, pass and offset, so the verifier can regenerate
expected bytes with bounded memory. Diagnostic rereads retain the first mismatch.

The [Phase 8 review](audits/phase-8.md) records full Debug and Release suites,
the smaller runs after final changes, simulated failures and actual test writes.
The proposed 64 MiB manual verification on the owner's SSD remained pending
at handoff. Earlier logical scan results do not cover this file verification.

## Deferred engineering work

- Independent review and a small, explicitly budgeted verification on a
  selected device remain the next validation steps for Phase 8.
- Some scan block and rate combinations sustained roughly half the configured
  cap. Windows sleep granularity interacting with prepayment is a hypothesis.
  The [Phase 8 record](audits/phase-8.md#release-archive-and-phase-9-deferral)
  preserves the scan engine fingerprint. The pacing investigation was deferred
  to Phase 9.
- At the recorded handoff, Phase 9 and GUI development had yet to begin.
  ATA/HDD health support and persistent-file verification remain outside
  the implemented feature set.
