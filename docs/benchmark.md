# Storage benchmark

[Documentation](README.md) · [Safety model](../SECURITY.md) · [Engine internals](architecture.md#iocp-architecture-and-request-lifetime)

Use the benchmark to measure throughput, IOPS and request latency on a local volume.
The default engine uses overlapped I/O and an I/O completion port (IOCP). One
worker owns the requests. Use `--sync` at queue depth 1 for a blocking reference.

## Profiles

All four profiles work individually or with `--profile all`:

| Profile | CLI ID | Block | Queue depth | Threads |
| --- | --- | --- | --- | --- |
| SEQ1M Q8T1 | `seq1m-q8t1` | 1 MiB | 8 | 1 |
| SEQ1M Q1T1 | `seq1m-q1t1` | 1 MiB | 1 | 1 |
| RND4K Q32T1 | `rnd4k-q32t1` | 4 KiB | 32 | 1 |
| RND4K Q1T1 | `rnd4k-q1t1` | 4 KiB | 1 | 1 |

**Read-only benchmark tests still write the entire temporary file to initialize it.**
Every benchmark run needs `--confirm-writes`. The warning states preparation cost and the
cumulative budget. Without confirmation, no benchmark file is created. One owned,
fully initialized file is reused across the entire suite, including repetitions.

SEQ walks the file in order and wraps at the end. RND selects aligned offsets
within the file. Q is the configured queue depth and T is the number of I/O
workers. Software queue depth does not measure the physical device queue.

## Run a small check

Run PowerShell from the repository root after [building](building.md). Select a
local drive and an existing writable directory on that drive. Review both values
before running any of the examples.

```powershell
$exe = '.\build\mingw-release\diskpulse.exe'
$drive = Read-Host 'Target drive letter'
$directory = Read-Host 'Absolute path of an existing test directory on that drive'
```

This first check writes **8 MiB** once to prepare the file. Each of the four
profiles then runs two read measurements. The small working set and short
duration are useful for checking operation but poorly represent sustained performance.

```powershell
& $exe --drive $drive --directory $directory --profile all --repetitions 2 --size 8M --duration 1 --warmup 0 --read-only --write-budget 8M --confirm-writes
```

### Exercise a cumulative write budget

This separate run allows **1 MiB plus 8 KiB** across the entire suite. After
preparation, only two more 4 KiB writes fit. Expect limited or skipped rows.
The block size and queue depth override the standard profiles.

```powershell
& $exe --drive $drive --directory $directory --profile all --repetitions 2 --block-size 4K --queue-depth 2 --size 1M --duration 1 --warmup 0 --write-only --write-through --write-budget 1056768 --confirm-writes
```

Add `--require-complete` to return exit 6 for a safely incomplete suite.
For a synchronous all-profile suite, use `--queue-depth 1 --sync`. Ctrl+C
requests cancellation and cleanup.

## Benchmark CLI and suite configuration

Options use separate arguments. Duplicate/unknown options, conflicts, fractions,
signs, and integer overflow are rejected. `--help` and `--version` are standalone.
Sizes accept bytes or case-insensitive K/M/G/T, KB/MB/GB/TB, KiB/MiB/GiB/TiB suffixes;
all size suffixes mean powers of 1024. Throughput MB/s is decimal.

| Option | Behavior / default |
| --- | --- |
| `--drive` | Local A-Z drive, optionally `:` or `:\`; default C |
| `--directory` | Existing absolute directory on that drive; otherwise matching current directory, then matching user temp directory |
| `--profile` | One profile ID or `all`; default `seq1m-q1t1`; exact quoted display names also accepted |
| `--size` | 64 MiB default; 1 MiB-1 TiB, multiple of every selected block size |
| `--duration` | Whole measurement seconds per repetition/workload, 1-60; default 1 |
| `--warmup` | Whole warm-up seconds per repetition/workload, 0-30; default 0 |
| `--repetitions` | 1-10 per profile/workload; default 1 |
| `--block-size` | Power of two, 512 bytes-16 MiB; override applies to every selected profile |
| `--queue-depth` | 1-128; override applies to every selected profile; `--sync` requires 1 |
| `--threads` | Must remain 1 |
| `--sync` | Use the preserved native synchronous QD1 reference |
| `--read-only` / `--write-only` | Mutually exclusive; default runs both, read then write |
| `--write-through` | Add `FILE_FLAG_WRITE_THROUGH`; default off |
| `--write-budget` | Cumulative logical requested-write cap; default 256 MiB, maximum 1 TiB |
| `--confirm-writes` | Required authorization, even for read-only preparation |
| `--require-complete` | Return exit 6 for a safely incomplete budget/sample-limited suite |
| `--csv` / `--json` | Mutually exclusive stdout export; default is text |
| `--help` / `--version` | No benchmark I/O |

Explicit overrides win regardless of argument order. Profile names identify the
base profile; displayed/exported block size and queue depth are authoritative when
overrides are present. Without overrides, `all` uses each profile's native defaults.
Each selected configuration is validated before any file is created, and its device
alignment is checked before preparation writes. At most 80 result records are planned.

There is no fallback to another volume or the drive root. UNC/mapped network paths,
raw-device arguments, reparse-point ancestors, directory mount points, dot segments,
alternate data streams, and ambiguous trailing spaces/dots are rejected. Directories
are limited to 240 characters and 64 pinned ancestors. No elevation is attempted.

## Suite ordering, budgets, and result states

Order is fixed: profile table order, then repetition number, then read followed by
write. One file is created/prepared once. Preparation, all warm-ups, and all measured
writes share the same reservation counter. It is never reset between profiles or
repetitions. Later writes cannot borrow budget already reserved by outstanding or
failed requests. The configured budget must initially cover preparation plus at
least one selected write block when write workloads are enabled.

If less than one block remains, that write repetition is skipped. Read repetitions
may continue using the initialized file even when the write budget is exhausted.
A write warm-up can consume the remaining budget and leave its measurement skipped.
This fixed ordering favors earlier write profiles under a small budget; it is
explicitly reported, not hidden by redistributing or resetting the budget.

| Result status | Meaning |
| --- | --- |
| `complete` | Measurement reached its duration limit with nonempty valid metrics |
| `incomplete_budget` | Measurement stopped early because another block could not be reserved |
| `incomplete_sample_limit` | Measurement stopped at the bounded sample capacity |
| `skipped_budget` | No measurement was issued; preparation/earlier work/warm-up consumed the usable budget |
| `cancelled` | Cancellation occurred, or prevented this planned repetition from running |
| `error` | This repetition encountered an I/O/setup error |
| `skipped_error` | An earlier failure prevented execution |

Every planned repetition gets a record, including skipped ones. Attempt flags and
separate warm-up/measurement stop reasons avoid presenting a skipped run as zero
performance. Errors stop subsequent work; remaining records stay visible. Exit 0
means execution finished safely and can include budget-limited/skipped results;
check top-level `outcome`, `complete`, and each row's status for suite completion.
For strict automation, add `--require-complete` to return 6 for an incomplete
suite. Exported outcomes are `complete`, `incomplete`, `cancelled` and `failed`.
A duration-limited run with no completed requests is an error.

### Exit codes

| Exit | Meaning |
| --- | --- |
| 0 | Safe completion, possibly limited by budget or sample capacity |
| 2 | Invalid arguments |
| 3 | Unsupported suite plan |
| 4 | I/O, setup, accounting, output or cleanup failure |
| 5 | Missing write confirmation |
| 6 | Incomplete suite with `--require-complete` |
| 130 | Cancellation |

Reports are emitted after cleanup for executed runs, including cancellation and I/O
errors when possible. Failures before execution (such as invalid CLI arguments or
missing confirmation) only produce diagnostics, not a fabricated result document.

## Timing and statistics

`QueryPerformanceFrequency` is queried once per session; `QueryPerformanceCounter`
times each phase and request. Async request latency runs from just before submission
to the timestamp immediately after its IOCP packet is dequeued. It includes kernel
and completion-queue delay, not just device service time. Reference latency spans
`SetFilePointerEx` plus blocking `ReadFile`/`WriteFile`. Throughput includes loop,
accounting, and offset-generation overhead.

File creation, preparation, random-data generation, warm-up, phase-boundary flushes,
sample allocation, percentile sorting, and formatting are outside measured time.
Write-through cost within each `WriteFile` remains included when enabled. Without
write-through, completion does not establish power-loss durability: final flushing
is excluded and device caches affect results.

The async window begins immediately before filling the queue. The owner checks
elapsed QPC ticks before each submission and stops refilling at the deadline or
budget/statistics limit. Time/budget stops drain naturally; cancellation/errors
request cancellation and also drain. Successful requests observed after the deadline
are **included** in bytes, operations, and latency samples. The elapsed denominator
ends at the later of the stop decision and the last observed completion, so tail
bytes never use only the configured duration as their denominator. The output
reports after-deadline packet counts and whether the queue was drained. Final
flushing, percentile sorting, formatting, and cleanup are outside the window.
A shortened budget-limited run uses its actual elapsed time. The synchronous
reference likewise includes its final request and any deadline overrun. Empty or
invalid time intervals produce no performance result.

Results contain total bytes, completed operations, elapsed seconds, decimal MB/s
(1,000,000 bytes), binary MiB/s (1,048,576 bytes), IOPS, and mean/minimum/P50/P95/P99/
P99.9/maximum latency in microseconds. Throughput and IOPS use actual elapsed time.

Percentiles use **nearest rank**: sort N integer QPC samples and select
`ceil(N * percentile / 100)`, indexed from 1. P0 is the minimum; P100 is the maximum;
there is no interpolation. For `[10,20,30,40]`, P50 is 20. Integer rank arithmetic
is exact and the mean uses compensated summation.

Each collector retains at most **1,048,576 samples / 8 MiB**, plus metadata and
sorting overhead. The engine stops before another request when full, reports the
statistics-capacity stop, drains accepted requests, and uses actual elapsed time. No samples are
silently dropped or estimated. Warm-up has no sample collector. If write warm-up
consumes the remaining budget, measurement is reported as empty rather than
borrowing more write budget.

## Summary and aggregate conventions

Text output includes device/volume information, per-repetition throughput and
latency tables, actual block/QD, sample counts, elapsed time, status/stop reason,
IOCP diagnostics, write accounting, and cleanup status. Missing metrics print as
unavailable rather than zero. Latencies use microseconds; bytes/s, MiB/s and IOPS
use actual elapsed time. IOCP fields are unavailable for synchronous runs.

Aggregation is per base profile and workload. **Only duration-complete repetitions
with valid metrics are included**; limited, canceled, skipped, and failed rows remain
in the individual results and excluded counts. Aggregate definitions are:

- Throughput: sum of included bytes / sum of included elapsed seconds.
- IOPS: sum of included operations / sum of included elapsed seconds.
- Mean latency: operation-count-weighted mean of the included means.
- Minimum and maximum latency: extrema over included repetitions.
- Percentiles: **not aggregated**. JSON uses null and CSV uses an empty value for
  aggregate P50/P95/P99/P99.9. Individual exact nearest-rank percentiles are retained.

Percentile values are never averaged or labeled as pooled percentiles. The report
states the convention and included/planned repetition counts. A group with no
included repetitions has no aggregate performance values.

## Device information

The verified volume GUID and `FileIdInfo` identity from the owned file remain the
safety authority. Optional metadata does not weaken those checks. The report includes
drive, volume identifier, volume capacity and available space at setup, logical and
physical/effective sector sizes, and OS-reported physical disk numbers. Available
model, bus type and firmware revision are reported per disk.

`DeviceIoControl(IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS)` finds disk numbers, with
repeated extents deduplicated. `IOCTL_STORAGE_QUERY_PROPERTY` with
`StorageDeviceProperty` retrieves model, bus and firmware. Both volume and physical
device handles use **desired access 0** with `OPEN_EXISTING`, requesting no data
read/write access. No raw-device `ReadFile` or `WriteFile` is issued. Metadata queries
are optional, bounded to 64 KiB buffers and 16 unique disks, and never request elevation.

Malformed/truncated descriptors, bad string offsets, missing terminators, unavailable
queries, large topology responses, and virtual/unsupported layouts are handled by
availability flags, numeric query errors, and null/empty fields. More than 16 disks
is explicitly marked truncated. Model text is sanitized to printable ASCII. Physical
serial numbers and volume labels are not extracted or exported. NVMe Identify
responses necessarily contain serial bytes; health mode ignores that field and
clears its temporary Identify buffers. OS disk abstractions
may hide underlying RAID, Storage Spaces, virtual disks or bridge firmware details.
Available-capacity values describe the queried volume, not unallocated physical media.

## Machine-readable exports

Exports use a bounded 1 MiB serialization buffer, emit locale-independent numeric
text under the program's C locale, and put stdout in binary mode to preserve bytes
and avoid Windows CRLF doubling. No report destination is opened. Progress and paths
are written only to stderr in export mode. Do not combine the streams when parsing.

JSON schema version 1 contains `version`, `schema_version`, `qpc_frequency_hz`,
`exit_code`, `outcome`, `complete`, `limitations`, `aggregate_convention`, `parameters`, `volume`
(with `physical_disks`), `results`, `aggregates`, `writes`, and `cleanup`. Each result
contains profile, repetition, workload, actual block/QD, status, per-row completed
and reserved writes, and fields prefixed `warmup_` / `measurement_`. These include
attempt flags, metrics, stop reasons and all IOCP diagnostics. Warm-up has no latency
collector. Skipped metrics and unavailable metadata are null. Parameter fields named
`*_override` represent selected single-profile values or all-profile overrides;
`*_override_explicit` identifies whether the CLI override was explicitly supplied.

CSV is a **long-form** schema with one field/value per row:

```text
record_type,profile,repetition,workload,item,field,value
```

`record_type` is `run`, `parameters`, `volume`, `physical_disk`, `result`, `aggregate`,
`writes`, or `cleanup`. `item` identifies array entries; `profile`, `repetition`, and
`workload` identify measurements. Metadata records use repetition 0. Empty `value`
means unavailable/null. Numeric and boolean values use invariant text. Strings are
quoted with doubled embedded quotes; embedded newlines are quoted correctly. Text
cells starting with spreadsheet formula characters (also after ASCII spaces) receive a protective apostrophe;
JSON preserves their exact text. CSV therefore retains every metadata/diagnostic
field without multiplying wide table columns or discarding skipped repetitions.

The export is an explicit whitelist. It excludes temporary/directory paths, usernames,
credentials, device serial numbers, environment variables, command-line strings and
unrelated system information. The volume identifier is included because it identifies
the selected target. Reports contain logical write counts, not physical NAND writes.

### Save a report

This example writes **1 MiB** of preparation data and saves the report separately.
Use `--csv` in place of `--json` for CSV. Keep stderr separate from stdout.

```powershell
$json = & $exe --drive $drive --directory $directory --profile rnd4k-q1t1 --size 1M --duration 1 --read-only --write-budget 1M --confirm-writes --json
if ($LASTEXITCODE -ne 0) { throw 'Benchmark failed. Inspect stderr.' }
$json | Out-File -LiteralPath '.\diskpulse-small.json' -Encoding utf8 -NoClobber
```

## File safety and measurement limits

The benchmark creates one new temporary file and checks its volume identity,
alignment and free space before use. It reserves at least the larger of 1 GiB
and 5% of volume capacity as free-space headroom. Other processes can consume
space between checks. The report separates reserved bytes from completed writes.
Filesystem metadata and physical NAND write amplification fall outside this budget.

Caches, competing workloads, repeated data and completion observation delay can
affect results. DiskPulse uses its own measurement rules. Compare runs with the
same actual block sizes, queue depths, flags, engine and duration.

See [file creation and alignment](architecture.md#file-safety-and-io-design)
for the handle checks and [benchmark safety](../SECURITY.md#benchmark-files)
for cleanup and failure behavior.
