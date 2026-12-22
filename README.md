# DiskPulse

DiskPulse is a Windows 11 x64 command-line tool for measuring storage
performance, reading NVMe health information, scanning a logical range for
read errors and checking data written to a temporary file.

This project was generated entirely by GPT-6 Astra XHigh.

[User guides](docs/README.md) · [Build and test](docs/building.md) · [Security](SECURITY.md) · [Changelog](CHANGELOG.md)

## Choose a mode

| Goal | Mode | Storage data writes | Required confirmation |
| --- | --- | --- | --- |
| Measure throughput, IOPS and latency | [Benchmark](docs/benchmark.md) (default) | One new test file per suite | `--confirm-writes` |
| Read SMART counters, warnings and recent errors | [Health](docs/health.md) (`--health`) | None | None |
| Find slow or unreadable logical ranges | [Scan](docs/scan.md) (`--scan`) | None | `--confirm-scan` |
| Compare newly written data with expected bytes | [Verify](docs/integrity.md) (`--verify`) | One new test file per pass | `--confirm-write` |

**Even a `--read-only` benchmark writes the entire temporary file once.**
Use health mode to query a controller without preparing a file. Use scan
mode to test readability without writing test data.

## Requirements

- Windows 11 on x64. The program uses native Win32 APIs and C17.
- Benchmarking needs a writable local directory and enough space for the
  test file plus free-space headroom.
- NVMe health queries depend on Windows and driver support. Other buses
  may expose metadata only.
- Scanning requires native NVMe. Windows can deny raw read access to a
  standard user. DiskPulse reports the error without requesting elevation.
- Verification requires a fixed local NTFS volume with one extent on one
  native NVMe device.

DiskPulse has no third-party runtime dependencies, application networking,
telemetry, extra drivers, services or registry changes. The implementation
is independent of CrystalDiskMark, DiskSpd and CrystalDiskInfo.

## Quick start

From the repository root, [build the executable](#building-from-source) first.
In PowerShell, check the version and available options without starting a test.

```powershell
$exe = '.\build\mingw-release\diskpulse.exe'
& $exe --version
& $exe --help
```

### Inspect a drive

Choose the current drive letter. Check the device identity before using it
in another mode. Drive letters and disk numbers can change after a reboot.

```powershell
$drive = Read-Host 'Drive letter to inspect'
& $exe --health --drive $drive
```

Health counters may cover the entire device or controller. Exit 0 means SMART
data was obtained. Inspect the assessment and warnings separately.

### Run a small benchmark

This optional check writes **1 MiB** to a new file before measuring random
4 KiB reads at queue depth 1 for one second. Use the drive selected above
and an existing writable directory on that drive. Review both before running.

```powershell
$directory = Read-Host 'Absolute path of an existing test directory on that drive'
& $exe --drive $drive --directory $directory --profile rnd4k-q1t1 --size 1M --duration 1 --read-only --write-budget 1M --confirm-writes
```

This short check exercises the file and reporting path. For sustained tests,
review [profiles, repetitions and budgets](docs/benchmark.md) first. A budget
or sample limit can end a measurement early. Inspect the individual result
statuses or use `--require-complete` for strict automation.

### Check readability or data integrity

- [Read a 64 MiB range](docs/scan.md#check-a-small-range) to see which bytes
  Windows could read, how long requests took and where errors occurred.
  A readable range can still contain incorrect data.
- [Verify a 64 MiB file](docs/integrity.md#verify-a-64-mib-file) to write a
  known pattern, flush and reopen the file, then compare each byte.
  Verification tests only the newly created file.

## Safety and write limits

Benchmark preparation, warm-up and measured writes all share `--write-budget`.
Verification requires an explicit `--max-write` covering file size times
pass count. Both modes reserve bytes before issuing writes. These limits
cover application test data. Filesystem metadata and physical NAND write
amplification fall outside them.

DiskPulse creates its own temporary files and checks cleanup. Ctrl+C requests
cancellation. A blocked driver may delay shutdown. Check the reported cleanup
state after an interruption. Neither a successful scan nor a matching
readback proves physical NAND health or future reliability.

Read the [security model](SECURITY.md) for filesystem checks, raw-access
restrictions, driver assumptions and known limits.

## Saving reports

All modes support `--json` and `--csv` on stdout. Keep stderr separate for
progress and diagnostics. The shell controls the destination file. This
example saves a health report without overwriting an existing file.

```powershell
$report = & $exe --health --drive $drive --json
$healthExit = $LASTEXITCODE
if ($report) {
    $report | Out-File -LiteralPath '.\diskpulse-health.json' -Encoding utf8 -NoClobber
}
Write-Output "DiskPulse exit code: $healthExit"
```

Check the exit code and validate the report before consuming it. An incomplete
query can still provide useful fields. See the [mode-specific exit codes](docs/README.md#choose-a-measurement).

## Building from source

With CMake 3.21+, Ninja and MinGW-w64 x64 GCC available on PATH, run these
commands in PowerShell from the repository root.

```powershell
cmake -S . -B build/mingw-release -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DDISKPULSE_ENABLE_IO_SMOKE=OFF
cmake --build build/mingw-release
ctest --test-dir build/mingw-release --output-on-failure
```

The default configuration excludes the optional storage-write tests.
See [building and testing](docs/building.md) for CLion's bundled tools,
Debug builds, the opt-in suite and its write costs.

## Project status

**0.8.0-phase8** implements all four CLI modes. Independent review and a small
manual verification remain outstanding. The [development history](docs/development-history.md#deferred-engineering-work)
tracks the scan-rate investigation and other deferred work.

- [Documentation index](docs/README.md) for usage and output formats
- [Architecture](docs/architecture.md) for the source map and I/O lifetimes
- [Audit records](docs/audits/README.md) for findings, test scope and executable hashes
- [Changelog](CHANGELOG.md) for versioned changes

## License

DiskPulse is available under the [MIT license](LICENSE).
