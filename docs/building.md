# Building and testing DiskPulse

[Documentation](README.md) · [Architecture](architecture.md) · [Audit records](audits/README.md)

Use Windows 11 x64, CMake 3.21 or later, Ninja and a MinGW-w64 x64 GCC
toolchain with the Windows NVMe headers. The project requires C17 and disables
language extensions. CTest uses Windows PowerShell for the export fixtures.
CMake fetches no dependencies.

Run the examples in PowerShell from the repository root. Stop if any configure,
build or test command fails. Use a fresh build directory after moving a checkout
or changing compilers. CMake caches absolute paths.

## Choose the tools

If CMake, CTest, Ninja and GCC are on your PATH, use the following block.

```powershell
$cmake = (Get-Command cmake.exe -ErrorAction Stop).Source
$ctest = (Get-Command ctest.exe -ErrorAction Stop).Source
$gcc = (Get-Command gcc.exe -ErrorAction Stop).Source
$ninja = (Get-Command ninja.exe -ErrorAction Stop).Source
```

Alternatively, for CLion's bundled tools, adjust `$clionBin` to the actual
installation. These assignments are local to the PowerShell session.

```powershell
$clionBin = Join-Path $env:LOCALAPPDATA 'Programs\CLion\bin'
$cmake = "$clionBin\cmake\win\x64\bin\cmake.exe"
$ctest = "$clionBin\cmake\win\x64\bin\ctest.exe"
$gcc = "$clionBin\mingw\bin\gcc.exe"
$ninja = "$clionBin\ninja\win\x64\ninja.exe"
```

## Build and run the default tests

The arguments below select the compiler and build tool explicitly. A fresh
configuration defaults to `DISKPULSE_ENABLE_IO_SMOKE=OFF`. Pass it explicitly
when reusing a directory because a previous `ON` persists in the CMake cache.

```powershell
$tools = @('-G', 'Ninja', "-DCMAKE_C_COMPILER=$gcc", "-DCMAKE_MAKE_PROGRAM=$ninja")
& $cmake -S . -B build/mingw-release @tools -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DDISKPULSE_ENABLE_IO_SMOKE=OFF
& $cmake --build build/mingw-release
& $ctest --test-dir build/mingw-release --output-on-failure
.\build\mingw-release\diskpulse.exe --version
```

To also check a Debug build, use a separate directory.

```powershell
& $cmake -S . -B build/mingw-debug @tools -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON -DDISKPULSE_ENABLE_IO_SMOKE=OFF
& $cmake --build build/mingw-debug
& $ctest --test-dir build/mingw-debug --output-on-failure
```

In 0.8.0 the default suite registers **31 tests**. It covers unit tests, CLI
dispatch and synthetic exports without writing benchmark or verification
payloads. Building, logging and CTest itself still write ordinary files.
List configured tests with `& $ctest --test-dir build/mingw-release -N`.

GCC builds use `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`.
Checks remain active in Release. The [CMake configuration](../CMakeLists.txt)
also includes MSVC flags. The [Phase 8 validation](audits/phase-8.md)
covers MinGW GCC and makes no MSVC or sanitizer claim.

## Optional storage integration tests

**Enabling this option adds ten tests, including real temporary-file writes.**
Use a separate build directory on a volume suitable for these tests. The
complete 0.8.0 suite has 41 tests. The recorded per-configuration payload
was **16,334,848 bytes** (15,876,096 benchmark and 458,752 verification).
Running both configurations or repeating a run adds to the total. Plan for
reruns before starting. The storage fixtures run serially and use owned files
under the build directory. Raw scan calls use test substitutes.

```powershell
& $cmake -S . -B build/io-release @tools -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DDISKPULSE_ENABLE_IO_SMOKE=ON
& $cmake --build build/io-release
& $ctest --test-dir build/io-release -N
```

After reviewing the selected directory, registered tests and write budget,
run the suite once.

```powershell
& $ctest --test-dir build/io-release --output-on-failure
```

To disable these tests in that directory, reconfigure with
`-DDISKPULSE_ENABLE_IO_SMOKE=OFF` and check the list again. See the
[Phase 8 ledger](audits/phase-8.md#actual-cumulative-phase-8-write-ledger)
for historical accounting including reruns.

## GCC static analysis

This build enables `-fanalyzer` on production targets and disables test targets.

```powershell
& $cmake -S . -B build/audit-analysis @tools -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=OFF -DDISKPULSE_STATIC_ANALYSIS=ON
& $cmake --build build/audit-analysis
```

## Troubleshooting

| Symptom | Check |
| --- | --- |
| CMake refers to an old path | Set `-B` to a fresh directory and use that directory for subsequent build and test commands. |
| Architecture check fails | Check `& $gcc -dumpmachine` and select an x86_64 Windows toolchain. |
| NVMe structure checks fail | Verify the SDK headers against the [ABI requirements](health.md#abi-and-parser-validation). |
| Unexpected test count | Inspect `BUILD_TESTING` and `DISKPULSE_ENABLE_IO_SMOKE` in the selected build's `CMakeCache.txt`. |
| Executable or Ninja not found | Check the resolved paths in the same PowerShell session, including the actual CLion installation directory. |
