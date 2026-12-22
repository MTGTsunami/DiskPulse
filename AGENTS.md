# Working on DiskPulse

DiskPulse is a Windows 11 x64 storage CLI in C17. Keep the application
self-contained, with native Win32 APIs and no third-party runtime dependencies.
Follow the existing C naming, header layout and error handling in the module
you change. The build treats warnings as errors.

## Find the relevant context

- [README](README.md) describes the user-facing modes. [Architecture](docs/architecture.md)
  maps them to source files. Dispatch starts in [src/main.c](src/main.c).
- [Development history](docs/development-history.md#deferred-engineering-work)
  identifies pending work and the limits of the historical evidence.
- Read the relevant [mode guide](docs/README.md) and [security model](SECURITY.md)
  when changing storage behavior. Use the corresponding [audit](docs/audits/README.md)
  for regression history. Older line numbers refer to the reviewed snapshot.

## Preserve storage boundaries

- Keep health queries on the allowlist with access 0. Raw scan handles are
  read-only. Enforce both the selected range and device capacity in the reader.
  Preserve explicit selection, confirmation and cancellation behavior.
- Limit writes to newly created owned files. Preserve directory pins, volume
  and file identity checks, alignment, space checks and verified cleanup.
  A failed cleanup check must never trigger deletion of a replacement by name.
- Keep benchmark `--confirm-writes` and verification `--confirm-write` distinct.
  Account for benchmark preparation even for read-only measurements. Reserve
  full requests against the cumulative budget before issue, including warm-up.
- Retain outstanding buffers and handles until completion is established.
  Preserve the verification guard through the read-only reopen and keep the
  original mismatch visible after diagnostic rereads.
- Exercise failure cases with fixtures or substituted calls. Never inject
  faults into raw devices or user files. Historical drive letters, disk
  numbers and write budgets describe past runs only.

## Build and check a change

Use [building and testing](docs/building.md) for the exact CMake, Ninja,
MinGW-w64 and CTest commands. Use a fresh directory or explicitly configure
`-DDISKPULSE_ENABLE_IO_SMOKE=OFF` for the default suite. The CMake cache
persists this option. Inspect the registered tests with `ctest -N` in the
chosen build directory.

The opt-in suite writes real test data. When running authorized storage
tests, account for all configurations and reruns within the applicable
budget. Record actual bytes and cleanup separately from simulated counts.
Distinguish mock coverage, real hardware observations and unexecuted plans.

For CLI changes, check argument validation, exit codes and text/JSON/CSV
output. Keep diagnostics on stderr for structured exports. Preserve existing
regression coverage and add focused checks for new failure paths.

## Maintain the documentation

Update the relevant guide with user-visible behavior. Summarize versioned
changes in [CHANGELOG.md](CHANGELOG.md). Keep the CMake project version,
`DP_VERSION` and CLI smoke expectations consistent when changing versions.
Record design decisions in the development history and new review evidence
in a separate audit entry. Keep historical hashes and ledgers tied to their
original builds.

Use relative links, verify anchors and use generic examples that require
a deliberate target selection. Keep machine-specific logs, build artifacts
and private session transcripts out of the published documentation.
