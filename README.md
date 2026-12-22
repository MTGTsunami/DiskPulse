# DiskPulse

DiskPulse is an independent Windows 11 x64 storage benchmark, query-only NVMe
health tool, read-only logical scanner and owned-file integrity verifier in pure C17 using native Win32 APIs. No CrystalDiskMark,
DiskSpd, CrystalDiskInfo, or third-party implementation code is used.
It has no third-party libraries, dependency downloads, application networking,
telemetry, extra drivers, services or registry changes. Benchmarks and supported
health queries need no administrator rights; Windows may restrict raw scan reads.

This project was generated entirely by GPT-6 Astra XHigh.

## Status: Phase 8 implemented; independent review and small manual verification next

The default engine is **OVERLAPPED + IOCP**, with one I/O owner (T1). The native
synchronous QD1 reference remains available through `--sync`. All-profile suites,
1-10 repetitions, read-only device metadata, summary tables and JSON/CSV are available.
Phase 5 reviewed and hardened filesystem pinning, I/O failure recovery, measurement
classification, resource bounds and output handling. See [AUDIT.md](AUDIT.md) for
findings/evidence and [SECURITY.md](SECURITY.md) for the threat model and limitations.
Phase 6 adds independent NVMe health queries, exact 128-bit counters, bounded error
logs, explicit availability states and text/JSON/CSV output. See [HEALTH.md](HEALTH.md)
for commands, interpretation rules, exact conversions, supported interfaces and
Windows/NVMe references. Phase 7 adds an independent QD1 read-only logical scan,
bounded latency diagnostics, range maps, SMART comparisons and text/JSON/CSV.
See [SCAN.md](SCAN.md) for its safety boundary, exact measurement semantics and
limitations. Phase 8 adds independent owned-file data verification; see
[INTEGRITY.md](INTEGRITY.md). **Phase 9 and GUI development have not started.**
This remains an external-review candidate, not a claim of complete security or
production readiness.

Phase 7.2 addresses all six independent-review findings: native NVMe-only scans,
authorized-range enforcement inside the raw reader, exact Data Units Read/Written
comparisons, opt-in temperature monitoring, a default 16-initial-error circuit
breaker, and prepaid rate limiting with a one-block window burst bound. See
[SCAN.md](SCAN.md) for semantics and [AUDIT.md](AUDIT.md) for source locations/tests.
Phase 8 is described below; no ATA/HDD backend or GUI work was added.

## Owned-file data integrity

Verification creates a fresh owned temporary file for each pass, writes every byte,
flushes, closes its write handle, reopens read-only through an ownership guard, and
compares every returned byte with independently regenerated offset/pass-dependent
data. It uses QD1/T1 unbuffered file I/O, an explicit cumulative write budget, and
verified cleanup. Raw-disk verification is not supported. The initial target policy
is a fixed local **NTFS volume on one native NVMe device with one extent**.

Initial manual command for the Sabrent, only if F: still names the intended SSD:

```powershell
.\build\mingw-release\diskpulse.exe --verify --drive F --size 64M --max-write 64M --seed 12345 --confirm-write
```

This authorizes exactly 64 MiB of application test-data writes for one pass; it was
not executed automatically. The default directory is the explicitly selected drive
root. Add `--directory 'F:\ExistingDirectory'` to choose another existing directory
on F:. Optional `--temperature-limit 65 --temperature-interval 5` enables conservative
monitoring. `--passes N` requires a budget covering size*N. JSON/CSV go to stdout;
diagnostics/paths go to stderr. Exit **7** means a data mismatch. Rereads are diagnostic
only and cannot clear a mismatch. There is no write retry, repair, keep-file or
delayed power-cycle verification mode. See [INTEGRITY.md](INTEGRITY.md) for the exact
pattern, guard sharing model, accounting, exit codes and limitations.

Successful file verification does not prove all physical NAND is functional, future
reliability or sudden-power-loss persistence. No manual F: verification command,
raw scan, live SMART/thermal experiment or elevated command was run in development.

Phase 7.1 fixes failure-path identity and handle reporting after the owner's
non-elevated scan was correctly denied by Windows. Requested disk 1 and the
attempted PhysicalDrive1 path are now separate from unresolved/verified identity;
unknown numbers are never printed as disk 0. Cleanup distinguishes no handle
opened, all closed, cleanup failed and unknown. Partial-initialization close errors
are preserved and tested. See the [Phase 7.1 audit](AUDIT.md#phase-71-corrective-audit---december-2-2026)
for the complete path trace and exact raw-access call-site inventory.

NVMe namespace SMART retry now requires an advertised capability and an unsupported-
interface error. The Sabrent's observed error-log increase remains unattributed:
query-only commands can still be rejected/logged by a controller. No live queries
were issued to investigate it. ELPE raw and decoded counts are now explicit.

## Small read-only logical scan

Check the target identity first. The last verified mapping was F: -> disk 1,
Sabrent Rocket 4.0 1TB; disk numbers can change. Run the scan only if it still matches:

```powershell
.\build\mingw-release\diskpulse.exe --health --drive F
.\build\mingw-release\diskpulse.exe --scan --disk 1 --offset 0 --length 64M --block-size 1M --rate-limit 32M --confirm-scan
```

This reads only 64 MiB of the physical device. It creates no benchmark file and
issues no writes. `--drive F` instead selects volume-relative coverage. Explicit
`--length` or `--full`, and `--confirm-scan`, are required; there is no implicit
full-device scan. Unsupported topology is rejected. Access denial is reported
without elevation or fallback. Append `--json` or `--csv` for stdout exports.

Scan mode now rejects every bus except native NVMe. The reader enforces exactly
the requested interval, independently of the scan scheduler. For optional software
thermal stopping, add `--temperature-limit 65 --temperature-interval 10`; limits
are integer 30..85 C and intervals 1..300 seconds. Missing monitoring stops safely.
`--no-health` disables before/after snapshots but not explicitly enabled monitoring.
`--max-consecutive-errors 16` is the default; successful recovery does not reset the
initial-error streak. These reference commands were not run during this phase.

The engine reports successful-read coverage, failed/unverified/unscanned ranges,
latency histogram upper estimates, slow offsets/timestamps, retries and a bounded
region map. It requests cancellation without releasing a buffer used by an active
read. A blocked driver can delay cancellation. Live volumes are not locked or
snapshotted; TRIM/FTL/caches affect observations. **Logical readability does not
prove physical NAND integrity or correctness of stored data.** See [SCAN.md](SCAN.md).

No real raw scan was executed during Phase 7 validation. Both builds passed all
30 tests, and the final scan refinements passed all 23 tests without benchmark
writes in both configurations. Existing benchmark regression writes totaled
31,752,192 bytes; scan-test writes and real raw reads were zero. Details, current
Release hash and audit findings are below and in [AUDIT.md](AUDIT.md).

## Query-only storage health

These commands **do not create a benchmark file or write storage data** and do not
need `--confirm-writes`:

```powershell
Set-Location 'E:\Projects\DiskPulse'
.\build\mingw-release\diskpulse.exe --health --drive E
.\build\mingw-release\diskpulse.exe --health --drive F
.\build\mingw-release\diskpulse.exe --health --disk 0
.\build\mingw-release\diskpulse.exe --health --disk 1
.\build\mingw-release\diskpulse.exe --health --all-disks
.\build\mingw-release\diskpulse.exe --health --drive F --json
.\build\mingw-release\diskpulse.exe --health --drive F --csv
```

Exactly one target selector is required; only the optional output format may be
added. All benchmark settings, including `--confirm-writes`, are incompatible with
health mode. Drive selection reports the underlying device/controller scope, not
health statistics confined to that partition. Disk numbers can change after a reboot
or device removal; use drive selection when that better describes your intended target.

Supported health interface: documented Windows NVMe protocol-property queries using
access-0 handles. Identify Controller, SMART/Health log 0x02 and up to eight Error
Information log 0x01 entries are allowlisted. Log reads request retained asynchronous
events. There is no generic pass-through, privilege retry, log clearing, self-test,
feature change, firmware command, raw data write or surface scan. ATA/SATA/HDD/bridge
buses are detected, but their SMART attribute backend is explicitly deferred.

Health output includes raw values, conversions, units, availability, query method,
scope, Windows errors and rule-based reasons. Large counters and converted byte
products remain exact decimal strings in JSON. A Data Unit represents **512,000
bytes**, rounded upward by the device; its byte product is a quantized upper value,
not exact lifetime bytes. Raw zero Data Units means not reported. Temperatures use
Kelvin minus 273.15, with invalid/unreported values preserved as such.

Assessment categories are no reported critical warnings, device-reported warning,
device-reported critical condition, and unknown/insufficient data. Manufacturer
remaining endurance is labelled as an estimate, not failure probability. General
error-log counts alone do not imply failing NAND. **SMART cannot prove that every
logical sector or physical NAND block works.**

Health exit 0 means SMART acquisition succeeded for every selected disk, regardless
of assessment severity. Exit 6 means partial/unsupported acquisition; 4 indicates
discovery/output failure; 2 indicates invalid arguments. Optional Identify/error-log
limitations stay visible even when SMART succeeds. Exports go to stdout; diagnostics
go to stderr. No serial number, user path, credentials or unrelated environment
information is exported. See [HEALTH.md](HEALTH.md) for the full contract.

## Benchmark mode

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

## Conservative manual benchmark checks

Use an existing writable directory on the selected drive. These are functional
checks; small files and short durations are not representative SSD ratings.

```powershell
Set-Location 'E:\Projects\DiskPulse'

# All standard profiles, read-only, two repetitions: 8 MiB preparation writes total.
.\build\mingw-release\diskpulse.exe --drive E --directory 'E:\Projects\DiskPulse' --profile all --repetitions 2 --size 8M --duration 1 --warmup 0 --read-only --write-budget 8M --confirm-writes

# Small cumulative-budget exercise; 1 MiB + 8 KiB maximum, across all repetitions.
# Block/QD overrides deliberately make these customized profiles.
.\build\mingw-release\diskpulse.exe --drive E --profile all --repetitions 2 --block-size 4K --queue-depth 2 --size 1M --duration 1 --warmup 0 --write-only --write-through --write-budget 1056768 --confirm-writes

# JSON to stdout: all four standard read profiles, only 1 MiB preparation writes.
.\build\mingw-release\diskpulse.exe --drive E --profile all --size 1M --duration 1 --warmup 0 --read-only --write-budget 1M --confirm-writes --json
```

Replace `--json` with `--csv` for CSV. Progress, warnings, temporary paths, and
cleanup diagnostics go to stderr in either export mode. Do not merge stderr into
the export stream. To save JSON without overwriting an existing file:

```powershell
$json = & .\build\mingw-release\diskpulse.exe --drive E --profile rnd4k-q1t1 --size 1M --duration 1 --read-only --write-budget 1M --confirm-writes --json
if ($LASTEXITCODE -ne 0) { throw 'Benchmark failed; inspect stderr.' }
$json | Out-File -LiteralPath '.\diskpulse-small.json' -Encoding utf8 -NoClobber
```

DiskPulse itself never opens an export destination and has no overwrite flag.
Shell redirection is outside its control; use `-NoClobber` rather than `>` when
preserving existing files matters. The save example writes another 1 MiB of
benchmark preparation data, plus its small report file in the project directory.

For the reference engine, add `--sync` to an individual QD1 profile. A synchronous
all-profile suite requires `--queue-depth 1 --sync`; actual queue values remain
visible. Ctrl+C requests cancellation and verified cleanup.

## Build with the existing CLion toolchain

MinGW-w64/GCC is the primary development compiler. Use the CLion-bundled CMake,
Ninja, and GCC by absolute path; **no PATH changes or installations are needed**.
The following uses this workspace's installed CLion location:

```powershell
Set-Location 'E:\Projects\DiskPulse'
$clionBin = Join-Path $env:LOCALAPPDATA 'Programs\CLion\bin'
$cmake = "$clionBin\cmake\win\x64\bin\cmake.exe"
$ctest = "$clionBin\cmake\win\x64\bin\ctest.exe"
$gcc = "$clionBin\mingw\bin\gcc.exe"
$ninja = "$clionBin\ninja\win\x64\ninja.exe"

& $cmake -S . -B build/mingw-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug "-DCMAKE_C_COMPILER=$gcc" "-DCMAKE_MAKE_PROGRAM=$ninja" -DDISKPULSE_ENABLE_IO_SMOKE=OFF
& $cmake --build build/mingw-debug
& $ctest --test-dir build/mingw-debug --output-on-failure

& $cmake -S . -B build/mingw-release -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_COMPILER=$gcc" "-DCMAKE_MAKE_PROGRAM=$ninja" -DDISKPULSE_ENABLE_IO_SMOKE=OFF
& $cmake --build build/mingw-release
& $ctest --test-dir build/mingw-release --output-on-failure
```

GCC uses `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`. CMake requires
C17 and disables language extensions. Test checks stay active in Release, even
with `NDEBUG`. No dependencies are fetched. MSVC-oriented source and CMake flags
remain (`/W4 /WX /sdl /utf-8 /guard:cf`), but MSVC validation is not required or
claimed for this phase.

The normal thirty-one tests do not write benchmark or verification data. To explicitly authorize the
ten additional storage/target-volume/security integration tests, enable the option:

```powershell
& $cmake -S . -B build/mingw-debug -DDISKPULSE_ENABLE_IO_SMOKE=ON
& $cmake --build build/mingw-debug
& $ctest --test-dir build/mingw-debug --verbose

& $cmake -S . -B build/mingw-release -DDISKPULSE_ENABLE_IO_SMOKE=ON
& $cmake --build build/mingw-release
& $ctest --test-dir build/mingw-release --verbose
```

This option defaults to OFF in a fresh build directory and persists in each CMake
cache once enabled. The delivered Debug and Release caches have it ON for the
validated integration runs. Pass OFF as above to disable subsequent storage tests.
Each complete forty-one-test suite writes **16,334,848 bytes** (15,876,096 benchmark
and 458,752 verification bytes), with temporary files in
its build directory. Storage tests run serially and never target a raw device.

An optional analysis build uses the already installed GCC analyzer and performs no
benchmark I/O:

```powershell
& $cmake -S . -B build/audit-analysis -G Ninja -DCMAKE_BUILD_TYPE=Debug "-DCMAKE_C_COMPILER=$gcc" "-DCMAKE_MAKE_PROGRAM=$ninja" -DBUILD_TESTING=OFF -DDISKPULSE_STATIC_ANALYSIS=ON
& $cmake --build build/audit-analysis
```

No sanitizer runtime was located in this bundled toolchain. No tool installation
or PATH changes are required or performed.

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
For strict automation, add `--require-complete`: safe but incomplete suites then
return 6 instead of 0. Exported outcomes are `complete`, `incomplete`, `cancelled`,
and `failed`. A duration-limited run with no completed requests is an error.

Exit codes: 0 safe completion/limit; 2 invalid arguments; 3 unsupported suite plan;
4 I/O/setup/accounting/output/cleanup failure; 5 confirmation missing;
6 intentionally incomplete with `--require-complete`; 130 cancellation.
Reports are emitted after cleanup for executed runs, including cancellation and I/O
errors when possible. Failures before execution (such as invalid CLI arguments or
missing confirmation) only produce diagnostics, not a fabricated result document.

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

## File safety and I/O design

The directory is resolved through a volume GUID. Each ancestor is opened for
directory-list and read-attribute access, checked for reparse points, and held
without write/delete sharing. Attribute-only opens are not sufficient pins.
Substituted and non-native drive mappings are explicitly rejected.
These handles prevent path replacement while the benchmark is running. DiskPulse
creates a unique PID/QPC/sequence-named file using `CreateFileW`, **`CREATE_NEW`**,
exclusive sharing, and **`FILE_FLAG_DELETE_ON_CLOSE`**. Name collisions are retried;
an existing file is never opened for writing. Deletion belongs to that exact open
file object: there is no wildcard deletion or later pathname-based deletion.

The requested drive's volume GUID and root volume serial number are captured
before creation. `GetFinalPathNameByHandleW` and `FileIdInfo` then verify the owned
file's actual volume against both identities. The drive mapping is checked again
before preparation and each workload phase; mismatches fail before further writes.
The current directory cannot redirect a benchmark onto another drive. If neither
the working directory nor user temporary directory belongs to the selected drive,
provide `--directory` on that drive; DiskPulse will not fall back to another volume.

The absolute file path (possibly with a Windows extended-path prefix), `CREATE_NEW`
mode, and `FILE_FLAG_DELETE_ON_CLOSE` setting are printed before preparation.
After close, with ancestors still pinned, cleanup probes that exact path until
`ERROR_FILE_NOT_FOUND` or a short verification timeout. Permission errors, missing
parents, or a surviving file do not count as verified deletion. A failure produces
a nonzero exit code and the unverified path; no replacement file is deleted.

All benchmark handles use `FILE_FLAG_NO_BUFFERING`, optionally combined with
`FILE_FLAG_WRITE_THROUGH`. The IOCP engine additionally uses `FILE_FLAG_OVERLAPPED`;
the `--sync` reference handle does not. Compressed, encrypted, sparse, reparse, and multiply
linked test files are rejected. Benchmark data never targets raw disks or volumes. Optional metadata queries
open those objects with desired access 0; no data read/write rights are requested.
Alignment discovery uses the owned file. Ordinary directory handles are read-only.

`GetFileInformationByHandleEx(FileStorageInfo)` queries logical and physical/effective
sector sizes on the owned file. `FileAlignmentInfo` supplies the buffer alignment
mask. Required request alignment is the largest reported physical/effective sector
size; buffer alignment also satisfies the mask. Invalid, unavailable, or excessive
geometry causes failure, with no guessed geometry or buffered fallback. Each
request validates its address, length, offset, and file bounds. `VirtualAlloc`
uses checked padding to align the buffer; the original allocation is retained for
`VirtualFree`. See Microsoft's [file buffering guidance](https://learn.microsoft.com/en-us/windows/win32/fileio/file-buffering)
and [FILE_STORAGE_INFO reference](https://learn.microsoft.com/en-us/windows/win32/api/winbase/ns-winbase-file_storage_info).

Before creation, `GetDiskFreeSpaceExW` must show sufficient available space for the
cluster-rounded file plus **max(1 GiB, ceil(5% of volume capacity))**. Space is
rechecked before every preparation block and each workload phase. These checks
cannot reserve space against other applications consuming it concurrently.

The complete file is written sequentially with deterministic SplitMix64 data,
varying across preparation blocks, and flushed before reads begin. There is no
zero-fill, sparse-file, or privileged valid-data-length shortcut. Write measurements
reuse deterministic pseudo-random data generated for each independent slot before
the timed region.
Random offsets use rejection sampling to avoid modulo bias; sequential offsets
wrap at file end. All requests stay within the initialized file.

Every write reserves its full length **before issue**, including preparation and
warm-up. Failed or partial requests are not refunded. Separate counters report
Win32-reported completed bytes for preparation, warm-up, and measurements, plus the
reserved total and cap. Partial completions stop the workload and are never counted
as successful I/O operations. Unreported effects of a failed device request cannot
be measured by this counter. Filesystem metadata and physical NAND write amplification
are outside the logical byte budget.

## IOCP architecture and request lifetime

One T1 owner performs all submissions, completion dequeues, budget reservation,
and statistics updates. There is no completion thread pool and no locking between
I/O workers. The existing main-thread controller remains solely for console
cancellation and joining the I/O owner, including the synchronous reference path.

Each queue slot has its own `OVERLAPPED`, submission timestamp, lifecycle state,
and non-overlapping aligned buffer slice. One padded `VirtualAlloc` pool backs the
slices. Padded strides must fit within 256 MiB, plus at most one alignment unit of
leading padding; metadata and the bounded 8 MiB latency collector are separate.
The preparation buffer is released before allocating the async pool. Buffers are
populated/touched before timing. Offsets live in each `OVERLAPPED`, so async I/O
does not race a shared file pointer.

`CreateIoCompletionPort` associates the file with a private port. The owner fills
at most Q slots, then calls `GetQueuedCompletionStatus`, accounts for the returned
request, and refills only that now-idle slot if limits permit. Lifecycle rules are:

- Immediate success and `ERROR_IO_PENDING` both retain the slot until a completion
  packet is received. Success-notification suppression is never enabled.
- Immediate submission failure reserves no completion packet; it is reported as a
  rejected submission. Other accepted requests are canceled and drained.
- A failed dequeue with a non-null `OVERLAPPED` is still a request completion.
  The request is retired once, and partial bytes are accounted for without adding
  a successful operation or latency sample.
- Duplicate retirement/reissue of a waiting slot is rejected. For a fully drained
  phase, accepted submissions equal observed completion packets. Immediate
  successes plus pending returns equal accepted submissions.
- Write bytes are reserved before every `WriteFile`. The single owner includes
  outstanding requests in the reservation, so QD32 cannot overrun a small budget.
  Failed/partial writes are not refunded.
- Latency sample space is reserved implicitly by `completed samples + outstanding
  requests`; the engine stops before this would exceed capacity.

Preparation uses the same owned file but waits for one request at a time on a
private event. The low event-handle bit suppresses IOCP packets for preparation;
measurement requests use the IOCP without that bit. The synchronous reference
uses ordinary blocking `ReadFile`/`WriteFile` and `SetFilePointerEx` instead.
See Microsoft's [completion notification rules](https://learn.microsoft.com/en-us/windows/win32/api/ioapiset/nf-ioapiset-getqueuedcompletionstatus).

Ctrl+C/Ctrl+Break set an interlocked token. The async owner stops issuing, calls
`CancelIoEx`, and continues dequeuing until every accepted request is retired.
Cancellation may race successful completion; both outcomes are accounted for.
`ERROR_NOT_FOUND` from cancellation does not imply that queued completions have
been drained. Request storage is not freed and the file/port are not closed while
requests remain outstanding. A permanent IOCP wait failure triggers cancellation
and direct `GetOverlappedResult` recovery; `fallback_completions` records those
retirements separately from observed IOCP packets. A poisoned session cannot start
another phase. If completion cannot be proven, buffers/requests/handles are retained
until process teardown, with failure and unverified cleanup reported. No potentially
live OVERLAPPED is kept on a disappearing preparation stack.
Warm-up uses this same drain barrier before measurement
starts. The synchronous reference still supports `CancelSynchronousIo` from the
controller. Driver cancellation can take time; see Microsoft's
[CancelIoEx lifetime contract](https://learn.microsoft.com/en-us/windows/win32/api/ioapiset/nf-ioapiset-cancelioex).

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

## Phase 8 validation and current Release

Debug and Release passed the full **41/41 CTests**, preserving the existing 32.
A final native-readiness hardening change passed **35/35 focused tests in each
configuration**, including all unit/export tests and the owned verification I/O
checks. Subsequent test-only timing/mismatch assertions also passed. Clean builds
and GCC static analysis used warnings as errors; the final change was reanalyzed.

Actual cumulative development data writes, including reruns: **33,914,880 bytes**,
under the declared **67,108,864-byte (64 MiB)** cap. This consists of 31,752,192
benchmark bytes and 2,162,688 verification bytes. The empty guard probe and mock
fault tests wrote zero data bytes. File cleanup checks passed. Source/build/log/
archive writes, filesystem metadata, OS activity and NAND amplification are outside
this application test-data ledger. See [AUDIT.md](AUDIT.md) and
`build/phase8-evidence/write-ledger.json` for the per-run accounting.

- Release: `build/mingw-release/diskpulse.exe`, **0.8.0-phase8**, **376,345 bytes**.
- SHA-256: **171A7E616CB039CF0EDCFDEA04AB6B2F2A62D2461E5B783F3EF66EB86970ACAD**.
- Direct imports: **KERNEL32.dll**, **msvcrt.dll**; no new runtime DLL dependency.
- Source review archive: `build/phase8-evidence/DiskPulse-0.8.0-source.zip` with a
  SHA-256 sidecar, per-entry source hashes, review notes and the write ledger.
- Evidence: `build/phase8-evidence/` includes full/focused CTest, build/analyzer logs,
  synthetic corruption reports and PE/import inspection.
- Added `include/integrity.h`, six `src/integrity_*.c` modules, `INTEGRITY.md`, native/
  mock/pattern/CLI/export/guard integration tests, and their fixtures. Reused audited
  pinning/space/alignment helpers and SMART comparison functions. Existing scan
  pacing is byte-for-byte unchanged.

The owner reports successful Phase 7.3 Sabrent scans at 64 MiB, 1 GiB, 16 GiB and
full-device scope. The full scan covered 1,000,204,886,016 bytes in 238,468 requests,
with no read/unverified/unreadable/unscanned bytes, a maximum latency of 5.022600 ms,
745/745 temperature polls and maximum 51.85 C. These are supplied prior hardware
results, not tests rerun by this development session. See SCAN.md for the full record.
The observed scan rate shortfall at some settings is deferred to Phase 9; no pacing
algorithm or Windows timer settings were changed.

This implementation is prepared for independent review. Passing tests does not
establish complete security or production readiness. Important remaining limits
include NTFS-only verification, OS/driver sharing contracts, blocked synchronous
calls, live filesystem races and lack of power-loss/physical NAND validation.

## Historical Phase 7.2 validation

All 31 existing tests remain, with expected behavior corrected and one new
`unit_scan_hardening` target. Debug/Release clean builds use the existing CLion
MinGW GCC/CMake/Ninja with warnings as errors. The GCC analysis build is also clean.
Both full CTest suites passed **32/32 tests**.
The new tests exercise native range gates, non-NVMe rejection, exact large-counter
comparisons, SMART-only polling and identity failures, thermal stops/loss/cancellation,
initial-error streaks, and prepaid timing including overflow, first/last requests,
retries/subdivision and bounded catch-up behavior. All new scan/thermal paths use mocks.

No actual raw scan, live health query, elevation, dependency installation, PATH change,
or Windows configuration change occurred. The declared benchmark regression cap is
64 MiB including reruns; actual benchmark regression writes totaled **31,752,192
bytes** (15,876,096 per configuration). Completed counts and full validation are recorded in
[AUDIT.md](AUDIT.md) and `build/phase72-evidence/write-ledger.json`.

- Historical Release: the then-current `build/mingw-release/diskpulse.exe`, version **0.7.2-phase7.2**.
- Size: **312,242 bytes**.
- SHA-256: **F6FA7A0F3B91C645E6F5DC7B07FF3271B1F824F713263A55929B41EB617D7B8C**.
- Direct DLL imports: **KERNEL32.dll**, **msvcrt.dll**; no new runtime dependency.
- Evidence: `build/phase72-evidence/`, including build/analyzer/CTest logs,
  synthetic reports, source hashes and the data-write ledger.
- Follow-up review archive: `build/phase72-evidence/DiskPulse-0.7.2-source.zip`.
  It contains an explicit source/test/documentation allowlist and review manifests;
  no build cache, IDE/user settings or executable is included.

The remaining limits include trusted driver/sensor reporting, blocked synchronous
calls delaying checks, unavailable real-hardware thermal validation, and the
logical-readability versus NAND-integrity distinction. Passing tests does not prove
complete security or production readiness. Independent follow-up review is expected.

## Historical Phase 7.1 validation

Clean Debug/Release builds passed **31/31 CTests each**, preserving every existing
Phase 7 test. After a final label/field clarification separating read readiness
from identity verification, all 14 affected checks passed again in both builds.
GCC static analysis was rebuilt from scratch and the final change reanalyzed without
diagnostics. Warnings remain errors. New native-call fixtures cover the exact denied
command through parser/open/worker/report, resolution failures, mismatches, topology,
metadata, low-memory paths, partial initialization and failed closes. JSON/CSV/text
are checked together. Protocol fixtures verify request fields, RAE, capability-gated
retry and ELPE boundaries without live device commands.

| Phase 7.1 execution | Actual benchmark bytes written |
| --- | ---: |
| Focused/mock regressions and synthetic reports | 0 |
| Debug full CTest | 15,876,096 |
| Release full CTest | 15,876,096 |
| **Total** | **31,752,192** |

The declared cap was 67,108,864 bytes including reruns. Raw scan reads/writes and
live health queries were **zero** during this corrective audit. Existing benchmark
temporary-file cleanup passed. Source/build/report writes, filesystem metadata,
OS activity and NAND amplification are excluded from this data-write ledger.

- Historical executable: the then-current `build/mingw-release/diskpulse.exe`, version **0.7.1-phase7.1**.
- Size: **301,765 bytes**.
- SHA-256: **D8D11483E890353CF7C726DA38B310E29A857FBAC7F0D316433508898F85AA97**.
- Direct imports: **KERNEL32.dll**, **msvcrt.dll**. No new runtime dependency.
- Evidence: `build/phase71-evidence/` contains clean build/analyzer logs, full CTest
  logs, synthetic denied-open text/JSON, PE imports, source hashes and write ledger.
- Changed: scan target/native/worker/report state; health query gating, ELPE/error
  context output; health/metadata close error propagation; affected headers,
  regression fixtures, CMake/version and documentation. Benchmark engines are unchanged.

Independent external review remains recommended before elevated testing. Actual raw
driver behavior/cancellation is unvalidated, and the NVMe error-log issuer is unknown.
No new ATA/HDD support, Phase 8, GUI, elevated command or Windows security change occurred.

## Historical Phase 7 validation

Debug and Release passed **30/30 CTests** each. All 24 existing tests remain; five
scan unit tests and one synthetic JSON/CSV test were added. After final bus-topology
and report refinements, all 23 tests without benchmark writes passed again in both
configurations. Warning levels remain unchanged with `-Werror`; GCC `-fanalyzer`
completed without diagnostics. No software was installed or PATH modified.

Native scan APIs are substituted in tests: access flags, identity/topology and
alignment, INT64/uint64 bounds, final sectors, partial/failed reads, cancellation,
retry/subdivision caps, coverage, raw-buffer clearing, 1.5 million histogram samples,
event limits, before/after SMART and exports are tested without raw-device reads.
No administrator request, real raw scan, full-device scan, surface write, hardware
fault injection, Phase 8 or GUI work was performed. Driver/hardware validation and
independent review remain outstanding; tests are not a security certification.

| Phase 7 execution | Actual benchmark-data bytes written |
| --- | ---: |
| New scan fixtures, health fixtures, focused reruns and analysis | 0 |
| Debug complete CTest | 15,876,096 |
| Release complete CTest | 15,876,096 |
| **Total** | **31,752,192** |

This is within the predeclared 64 MiB cap including reruns. The scan engine issued
zero writes; tests issued zero real raw reads and no live health queries. Build,
source, evidence/report files, filesystem metadata and physical NAND amplification
are outside this application benchmark-data ledger. Existing temporary benchmark
files were cleaned up and verified by their regression tests.

- Version: `0.7.0-phase7`; the then-current `build/mingw-release/diskpulse.exe`.
- Size: **295,929 bytes**.
- SHA-256: **271E296C4C172B49DC137B6AF9CEFC3D032FED4EEA20E8A1D96578BE81E820D7**.
- Direct imports: **KERNEL32.dll**, **msvcrt.dll**, both Windows components.
- An executable-only copy ran `--version` with no adjacent DLLs and unchanged PATH.
  No CLion runtime DLL is imported; a clean Windows VM was not tested.
- Evidence: `build/phase7-evidence/` contains complete/final focused CTest logs,
  build/analyzer logs, PE imports, write ledger, source hashes and executable copy.
- New implementation: `include/scan.h` and `src/scan_{cli,device,engine,run,report}.c`;
  new scan tests/fixtures, `SCAN.md`; changes to main/help/version, NVMe descriptions,
  ELPE tests, CMake and security/audit documentation. Benchmark engines are preserved.

## Historical Phase 6 validation

Phase 6 preserves all 19 existing regression tests and adds four health unit tests
and a synthetic JSON/CSV integration test. Full Debug and Release CTest suites passed
**24/24 tests each**, with compiler warnings treated as errors. GCC's existing static
analyzer completed cleanly. Extra uint64-boundary/invalid-namespace assertions were
then added to the existing parser test and passed in both configurations with zero
benchmark writes; production executable bytes were unchanged.

Read-only live validation succeeded without escalation:

| Target | OS disk | Model | Firmware | Identify / SMART / Error log |
| --- | ---: | --- | --- | --- |
| E: | 0 | CT2000P2SSD8 | P2CR033 | Available / Available / Available |
| F: | 1 | Sabrent Rocket 4.0 1TB | RKT401.3 | Available / Available / Available |

Both recorded snapshots reported no critical warnings, not a guarantee of complete
media health. Release all-disk enumeration, direct-disk text and direct-disk CSV
queries also succeeded. Access-denied, malformed and unsupported cases are tested
synthetically and remain explicit outcomes on other systems. No additional tools,
drivers, services, privileges, PATH changes or Windows configuration changes were used.

### Phase 6 write ledger

| Execution | Actual storage benchmark-data writes |
| --- | ---: |
| All health queries and health fixtures | 0 |
| Debug complete CTest (existing benchmark tests) | 15,876,096 |
| Release complete CTest (existing benchmark tests) | 15,876,096 |
| **Total Phase 6** | **31,752,192** |

The predeclared cap was 64 MiB including reruns; there were no failed benchmark
reruns. Health mode itself performed no storage-data writes or benchmark initialization.
These counts exclude build/source/report/log writes, filesystem metadata and device
write amplification. All existing benchmark test files were removed.

### Historical Phase 6 executable

- Version: `0.6.0-phase6`; the then-current `build/mingw-release/diskpulse.exe`.
- Size: **240,795 bytes**.
- SHA-256: **14585374BA5FCE497F410C3C333E35E626263079C221B9CCAB78BF4BED9F11C8**.
- Direct imports: **KERNEL32.dll**, **msvcrt.dll**. No new runtime dependency.
- Evidence: `build/phase6-health-evidence/` contains full test logs, static-analysis
  output, live query snapshots, text/CSV checks, PE/import data and the write ledger.
- Added code: `src/health_cli.c`, `src/health_parse.c`, `src/health_io.c`,
  `src/health_report.c`, `include/health.h`, `include/nvme_compat.h`; added fixtures and
  health tests, and updated main dispatch/help, CMake and documentation.

Known health limitations: ATA/SATA SMART is deferred; driver/bridge support varies;
error logs are bounded to eight entries; scope can be Windows-selected on fallback;
queries may block in a driver; and SMART is not a sector/NAND integrity test.
[HEALTH.md](HEALTH.md), [SECURITY.md](SECURITY.md) and the Phase 6 addendum in
[AUDIT.md](AUDIT.md) document the exact policies and residual risks. Phase 7 is
described above; Phase 9 and GUI development remain unstarted.

## Historical Phase 5 validation, November 30, 2026

The following records the earlier 0.5.0 artifact and is retained for audit continuity;
its fingerprint is not the current Release fingerprint shown above.

Debug and Release built cleanly with the existing CLion-bundled MinGW-w64/GCC,
CMake and Ninja toolchain, warnings treated as errors. Both complete CTest suites
passed **19/19**. The later test-only leading-space CSV assertions also passed in
both builds without additional benchmark writes. GCC 15.2.0 `-fanalyzer` completed
without warnings for production sources; no warning was suppressed. ASan/UBSan
runtime libraries were not found, so no sanitizer run is claimed.

The audit identified and addressed one high, three medium and three low findings/
hardening items, plus two informational observations. No critical finding was
identified; this does not prove none exist. Details, root causes, affected functions,
remediations, test coverage, and remaining verification limits are in [AUDIT.md](AUDIT.md).

New regressions cover the previously ineffective attribute-only directory pin,
Unicode paths and redirected output, buffered output failures, permanent completion
port failure, unprovable completion quarantine, allocation failures, partial I/O,
cancellation races, invalid statistics capacity, aggregate overflow, empty duration
results, strict exit semantics, and independently calculated numeric/random-offset
fixtures. The native tests remain bounded and only mutate their own temporary files.

### Actual Phase 5 integration-write ledger

Predeclared cumulative limit: **64 MiB / 67,108,864 bytes**, including reruns.

| Execution | Actual benchmark bytes written |
| --- | ---: |
| Zero-data regressions / simulated I/O / static analysis | 0 |
| Debug complete CTest suite | 15,876,096 |
| Release complete CTest suite | 15,876,096 |
| Standalone Release read verification | 1,048,576 |
| **Total** | **32,800,768** |

These are Win32-reported completed benchmark-data bytes, not physical NAND writes.
They exclude builds, documentation/reports/logs, filesystem metadata and device
write amplification. All temporary benchmark files were removed. No destructive,
large-write, device-removal, power-loss or privileged tests were performed. No
escalation, installation, PATH change, registry/service/driver change was requested.

A complete test suite still writes 15,876,096 benchmark bytes: suite smoke 3,166,208;
exports 2,105,344; async smoke 5,341,184; synchronous smoke 4,214,784; console
cancellation 1,048,576; all other tests zero benchmark data. Pure simulated I/O
counters are not included as real writes.

### Archived Phase 5 artifact

- File: `build/audit-results-20261130/standalone/diskpulse.exe`, version `0.5.0-phase5`.
- Size: **196,947 bytes**.
- SHA-256: **FECAF9E042F2F049FFD8C0E8256DC8EEFDE65EE2A4DE8B02B0B775181A74C458**.
- Direct imported DLLs: **KERNEL32.dll**, **msvcrt.dll** (Windows components).
- The executable-only copy ran outside the build directory with no adjacent DLLs
  and unchanged PATH, completing a 1 MiB read benchmark and verified cleanup.
  CLion/MinGW runtime DLLs are not required by this artifact. A clean-VM/other-driver
  compatibility matrix and MSVC validation were not performed.

Archived evidence is in `build/audit-results-20261130/`: full Debug/Release CTest
logs, focused report regressions, static-analysis output, PE/import dumps, source
manifest, and standalone JSON/diagnostics. These ignored build artifacts should
be copied along with the source when handing off an external review.

## Conservative audit verification commands

These commands are for manual use; the F-drive benchmark was not run during the
audit. The benchmark writes **1 MiB once** for preparation, even though it is read-only.

```powershell
Get-FileHash -LiteralPath 'E:\Projects\DiskPulse\build\mingw-release\diskpulse.exe' -Algorithm SHA256
& 'E:\Projects\DiskPulse\build\mingw-release\diskpulse.exe' --version
& 'E:\Projects\DiskPulse\build\mingw-release\diskpulse.exe' --drive F --directory 'F:\' --profile rnd4k-q1t1 --size 1M --duration 1 --warmup 0 --read-only --write-budget 1M --confirm-writes --require-complete --json
```

A strict budget-limit check can use the earlier small write-budget example with
`--require-complete`; expect exit 6 and `outcome=incomplete`, not a complete score.

## Known limitations and external review

- T1 only; profiles/repetitions are serial. Small budgets favor earlier write profiles.
  Limited/skipped results remain visible and are excluded from duration-complete
  aggregates. Aggregate percentile pooling is not implemented.
- Unresponsive drivers can delay completion/cancellation. If completion cannot be
  established, resources are intentionally retained until process teardown and
  cleanup cannot be called verified. Safety takes precedence over forcing a deadline.
- Kernel/administrator/in-process tampering, hostile firmware, arbitrary completion
  packet injection, power loss and every adversarial filesystem race are not covered.
  Directory pins depend on correct OS/filesystem sharing behavior.
- Space/ACL/device changes can occur after checks. Custom/substituted mappings,
  reparse ancestors and unlistable directories fail closed. Long explicit directory
  names over 240 characters are rejected; Unicode coverage is not exhaustive.
- Metadata is best effort. Exports are stdout only; a caller's shell can overwrite
  a redirected file independently of DiskPulse. Use a no-clobber sink when saving.
- Device caches, repeated data, small working sets, observation delay and other
  device activity affect results. Software outstanding count is not a measurement
  of physical hardware queue depth. No CrystalDiskMark/DiskSpd equivalence is claimed.
- No destructive hardware faults, clean Windows VM, sanitizer runtime, or MSVC
  execution were validated. See the audit's explicit residual risks and evidence.

The codebase is ready to hand off for independent external review. It is **not**
declared completely secure or production-ready because tests passed. Phase 9
and GUI development remain unstarted.

## Phase 5 source changes

Added `AUDIT.md`, `SECURITY.md`, `tests/test_audit_filesystem.c`,
`tests/test_audit_contract.c`, and `tests/test_audit_faults.c`. Hardened directory
pinning/mapping checks, preparation and IOCP failure lifetimes, byte accounting,
statistics/aggregation bounds, Unicode/output error handling, CSV hardening and
exit/report contracts. Updated affected headers, regression fixtures, CMake's
optional static-analysis mode and this README. See the source manifest for exact
reviewed file hashes.

Licensed under the [MIT license](LICENSE).
