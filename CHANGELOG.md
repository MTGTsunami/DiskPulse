# Changelog

These entries summarize versioned development milestones. For the reasoning
behind changes, see [development history](docs/development-history.md).
The [audit records](docs/audits/README.md) identify the binaries tested.

## Unreleased

- Reorganized the user guides, build instructions, architecture notes and
  audit records. Replaced machine-specific command examples with explicit
  target selection.

## 0.8.0

- Added [file verification](docs/integrity.md) with deterministic data,
  read-only reopening, byte comparisons and bounded diagnostic rereads.
- Added a cumulative verification budget, per-pass accounting and exit 7
  for data mismatches.

## 0.7.2

- Restricted [scans](docs/scan.md) to native NVMe and enforced the selected
  range inside the reader.
- Added optional temperature monitoring, a consecutive-error stop and exact
  comparisons of SMART Data Units Read and Written.
- Changed rate limiting to prepay every attempt, including retries.

## 0.7.1

- Fixed misleading disk identity and handle cleanup reporting after failed opens.
- Restricted SMART namespace retries to supported cases and exposed raw and
  decoded error-log capacity.

## 0.7.0

- Added read-only scans of explicitly selected disk or volume ranges,
  bounded recovery, latency histograms, coverage maps and SMART comparisons.

## 0.6.0

- Added [NVMe health queries](docs/health.md) with exact 128-bit counters,
  warning assessments, recent error entries and text, JSON and CSV output.

## 0.5.0

- Hardened benchmark directory pinning, drive mapping, completion recovery,
  accounting and report handling.
- Added strict completion checks for [benchmark automation](docs/benchmark.md#exit-codes).

## 0.4.0

- Added all-profile suites, repetitions and a shared write budget with
  explicit incomplete and skipped results.
- Added device metadata, repetition summaries and JSON/CSV exports.

## Earlier milestones

- [Phase 3](docs/development-history.md#phase-3) added asynchronous IOCP
  benchmarking, target-volume verification and cleanup checks.
- [Phase 2](docs/development-history.md#phase-2) introduced synchronous
  sequential and random file benchmarks with bounded preparation writes.
- [Phase 1](docs/development-history.md#phase-1) established the C17 CLI,
  input validation, alignment helpers and percentile statistics.
