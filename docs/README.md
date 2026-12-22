# DiskPulse documentation

[Project overview](../README.md) · [Build and test](building.md) · [Security model](../SECURITY.md)

## Choose a measurement

| Question | Guide | What to inspect |
| --- | --- | --- |
| How fast is file I/O? | [Benchmark](benchmark.md) | Actual queue depth, completed repetitions, throughput, IOPS and latency |
| What does the NVMe controller report? | [Health](health.md) | Critical warnings, field availability, counter units and scope |
| Can Windows read a specific range? | [Scan](scan.md) | Unique coverage, errors, retries and latency distribution |
| Do newly written bytes match on readback? | [Verification](integrity.md) | Per-pass comparisons, mismatch offsets and cleanup |

For command examples, start at the top of each guide. For automation, compare
the exit semantics for [benchmark](benchmark.md#exit-codes),
[health](health.md#reports-and-exit-codes), [scan](scan.md#exit-codes)
and [verification](integrity.md#reports-and-exit-codes). See also
[saving reports](../README.md#saving-reports).

## Work on the project

- [Building and testing](building.md) covers tool selection, default tests,
  optional storage writes and static analysis.
- [Architecture](architecture.md) maps each execution path to source files
  and explains request ownership and cancellation.
- [Security](../SECURITY.md) describes access restrictions, trust assumptions,
  privacy and reporting issues.
- [Agent instructions](../AGENTS.md) summarize repository conventions and checks.

## Trace a change

- [Changelog](../CHANGELOG.md) summarizes user-visible changes by version.
- [Development history](development-history.md) explains design choices,
  hardware observations and outstanding work.
- [Audit records](audits/README.md) preserve review findings, regression
  coverage, write ledgers and build fingerprints by phase.
