# Architecture

[Documentation](README.md) · [Security model](../SECURITY.md) · [Build and test](building.md)

DiskPulse is a Windows x64 C17 executable. [CMake](../CMakeLists.txt) links
the CLI and tests against the same `diskpulse_core` static library. Public
declarations for these modules live in [include](../include). The four modes
have separate parsers, execution paths and reports.

## Entry point and dispatch

[`wmain`](../src/main.c) checks for verification, scan and health selectors
in that order. Each selected parser rejects mixed modes and returns on error.
The remaining arguments go to the benchmark parser, which also handles
standalone `--help` and `--version`.

```mermaid
flowchart TD
    cli["wmain"] --> verify["--verify"]
    cli --> scan["--scan"]
    cli --> health["--health"]
    cli --> bench["Benchmark parser"]
    bench --> info["Help or version"]
    bench --> suite["Suite plan and owned file"]
    suite --> asyncIO["Overlapped IOCP"]
    suite --> syncIO["Synchronous QD1"]
    verify --> file["New file per pass and guarded reopen"]
    scan --> raw["Bounded read-only disk or volume handle"]
    health --> queries["NVMe property queries"]
    scan -.->|Optional SMART queries| queries
    verify -.->|Optional SMART queries| queries
```

## Source map

| Area | Start here | Responsibility |
| --- | --- | --- |
| Benchmark | [benchmark.c](../src/benchmark.c), [suite.c](../src/suite.c) | Profiles, validation, planning, execution and aggregation |
| File I/O | [io_engine.c](../src/io_engine.c), [io_async.c](../src/io_async.c) | Pinned directories, owned file, alignment, reservation, synchronous and asynchronous transfers |
| Measurements | [statistics.c](../src/statistics.c), [report.c](../src/report.c) | Timing samples, benchmark metrics and serialization |
| Device metadata | [disk_info.c](../src/disk_info.c) | Volume mapping, device descriptors and verification target qualification |
| Health | [health_cli.c](../src/health_cli.c), [health_io.c](../src/health_io.c), [health_parse.c](../src/health_parse.c), [health_report.c](../src/health_report.c) | Device discovery, property queries, parsing and reports |
| Scan | [scan_cli.c](../src/scan_cli.c), [scan_run.c](../src/scan_run.c), [scan_device.c](../src/scan_device.c), [scan_engine.c](../src/scan_engine.c), [scan_report.c](../src/scan_report.c) | Controller, raw read gate, scheduling, coverage and reports |
| Verification | [integrity_cli.c](../src/integrity_cli.c), [integrity_run.c](../src/integrity_run.c), [integrity_file.c](../src/integrity_file.c), [integrity_engine.c](../src/integrity_engine.c), [integrity_pattern.c](../src/integrity_pattern.c), [integrity_report.c](../src/integrity_report.c) | Plan, file identity, readback, data generation, comparison and reports |
| Shared helpers | [utils.c](../src/utils.c) | Numeric parsing, alignment, paths, deterministic random values and output |

## Benchmark execution

A suite chooses profiles and workloads up front. It initializes one file, then
runs profiles, repetitions and workloads serially. All requests share the
same write reservation counter. The [benchmark guide](benchmark.md) defines
the measurement window, nearest-rank percentiles, aggregate inclusion and
serialization rules.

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

## Device discovery and health

Benchmark metadata is best effort. Verification requires a qualified NTFS
target on a single native NVMe extent. The raw scan reader also checks the
selected range and the identity of its own handle. These checks serve different
purposes and have distinct failure paths.

Health uses zero-access handles for bounded property queries. The SDK layout
checks live in [nvme_compat.h](../include/nvme_compat.h). The parser validates
descriptor bounds before decoding wire fields. The [health guide](health.md)
documents counter precision, unavailable values and query scope. Monitoring uses
a separate SMART-only query so polling avoids repeated Identify and error-log
requests.

## Scan and verification workers

Both modes use a single synchronous worker. A controller requests cancellation
and waits for the worker to return. A blocked driver call can delay shutdown.
The engines accept narrow backends so tests can inject failures without
accessing a raw disk.

- **Scan** keeps the raw handle private to the device module. The engine schedules
  sequential reads, bounded retries and subdivisions. The reader checks capacity
  and the authorized interval independently. [Coverage](scan.md#measurement-and-coverage)
  counts each verified byte once even when several attempts transfer it.
- **Verification** creates a new file per pass, writes a reproducible pattern,
  flushes, closes the writer and reopens the guarded file for reading. The
  engine regenerates expected bytes and retains the first mismatch even if
  a diagnostic reread matches. See the [ownership transition](integrity.md#ownership-and-the-read-only-reopen-transition).

## Reports and failure handling

Each mode owns its text, JSON and CSV format. Read its exit code alongside
the selected scope, result status and cleanup fields. A setup failure can
prevent report creation. An output failure can leave a truncated stream even
after all device operations finished. The [export tests](../tests) exercise
the mode-specific formats. See [storage and privacy boundaries](../SECURITY.md)
for the distinction between owned-file writes, metadata queries and raw reads.
