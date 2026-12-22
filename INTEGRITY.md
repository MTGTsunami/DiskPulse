# SSD data-integrity verification

DiskPulse 0.8.0-phase8 adds independent `--verify` mode. Every pass exclusively
creates its own temporary file, writes deterministic data, flushes, closes the
write handle, reopens the same owned object read-only, and compares every returned
byte against independently regenerated expected data. It stops on the first I/O
error or mismatching block and verifies cleanup. It never rewrites a mismatch.

This covers **owned test-file contents**, not all SSD/NAND cells. It is not secure
erase, persistent/power-cycle verification, cryptographic authentication, a
guarantee of future reliability, or a data-recovery assessment. Phase 9 and GUI
development are not implemented.

## First manual validation: 64 MiB on the Sabrent

These commands are examples for the owner; they were **not automatically executed**.
F: must still identify the intended native NVMe SSD and have adequate free space.
No raw-device access privileges are needed for normal writable-directory operation.

```powershell
Set-Location 'E:\Projects\DiskPulse'
.\build\mingw-release\diskpulse.exe --verify --drive F --size 64M --max-write 64M --seed 12345 --confirm-write
```

This authorizes 67,108,864 application test-data bytes for one pass. The default
directory is the explicitly selected drive root, F:\. To select another existing
directory on F:, add `--directory 'F:\YourExistingTestDirectory'`. No other-drive or
temporary-directory fallback exists. Permission/target failures stop safely without
elevation. The program prints the owned file path and creation policy on stderr.

Optional monitoring and machine-readable output:

```powershell
.\build\mingw-release\diskpulse.exe --verify --drive F --size 64M --max-write 64M --seed 12345 --temperature-limit 65 --temperature-interval 5 --confirm-write --json
```

This is another 64 MiB write if executed. Replace `--json` with `--csv` as needed.
Larger/multiple-pass examples are explicit authorizations, not development tests:

```powershell
# Three fresh 64 MiB files, one at a time; 192 MiB cumulative application writes.
.\build\mingw-release\diskpulse.exe --verify --drive F --size 64M --passes 3 --max-write 192M --confirm-write

# Explicit 1 GiB scope/budget, for later owner-selected validation.
.\build\mingw-release\diskpulse.exe --verify --drive F --size 1G --max-write 1G --confirm-write
```

Use a no-clobber output sink to save reports. DiskPulse opens no export destination;
shell redirection is outside its protection. For example, collect JSON, save
`$LASTEXITCODE`, then use `Out-File -LiteralPath ... -Encoding utf8 -NoClobber`.
Do not combine stderr with structured stdout. A mismatch returns exit **7** even
when a diagnostic reread subsequently matches.

## CLI and bounds

Required: `--verify`, exactly one `--drive LETTER`, explicit `--size`, explicit
`--max-write`, and `--confirm-write` before file creation. Missing confirmation
returns 5 with zero file/data operations. Disk-number/raw-path targets, `--scan`,
`--health`, benchmark profile/read-only/write-only/duration/thread flags, unknown
options and duplicate options are rejected. There is no keep-file option.

| Option | Default / bounds |
| --- | --- |
| `--size SIZE` | Explicit; 512 bytes..1 TiB, initially multiple of 512; actual file/device alignment must also pass |
| `--max-write SIZE` | Explicit; at least size * passes; at most 8 TiB |
| `--passes N` | 1; 1..8; fresh exclusively created file per pass |
| `--block-size SIZE` | 1 MiB; power of two, 512 bytes..16 MiB; final request may be smaller and aligned |
| `--seed UINT64` | Generated from local clock/process information if omitted; exact chosen seed is reported |
| `--directory PATH` | Selected drive root; otherwise an existing local directory on that drive, max 240 characters |
| `--write-through` | Off; adds FILE_FLAG_WRITE_THROUGH; flushing is mandatory either way |
| `--rereads N` | 0; 0..2 diagnostic rereads of the first mismatching block |
| `--max-rereads N` | 16; 0..32 across the invocation; independent of file capacity |
| `--temperature-limit C` | Off; explicit integer 30..85 C enables monitoring |
| `--temperature-interval S` | 10; integer 1..300 seconds; requires a limit |
| `--no-health` | Disables before/after snapshots, not explicitly enabled temperature monitoring |
| `--json` / `--csv` | Mutually exclusive; default text |

Size suffixes use the existing binary parser: M/MB/MiB all mean 1,048,576 bytes.
Only a **fixed, local NTFS volume with exactly one extent on one verified native
NVMe device** is supported in Phase 8. Remote/removable, multi-extent, non-NVMe,
unknown and other filesystem targets are rejected before creating the test file.
ReFS support is deferred; the supported reopen model was tested on local NTFS.
Benchmark/health/scan target handling remains unchanged.

## Budget and allocation model

The plan is checked with overflow-safe arithmetic before creation:
`planned = size * passes`, `planned <= max_write`. Insufficient budgets reject the
whole plan; the program never reduces scope, increases authorization or retries
writes. There is no separate initialization pass: the first real pattern writes
fully initialize the file. Every primary request reserves its entire length before
the native transfer callback. Failed, partial, cancelled and preflight-rejected
reservations are never refunded. The native writer independently consumes each
reservation once and requires monotonic sequential writes within the test size.

| Ledger | Meaning |
| --- | --- |
| planned | Full requested application-data write volume |
| reserved | Bytes committed before transfer, including requests stopped before submission |
| attempted | Sum of lengths of issued WriteFile requests |
| reported_transferred | Valid OS-reported counts, including failed/partial writes |
| successful | Bytes from complete successful WriteFile calls only |

`successful <= reported_transferred <= attempted <= reserved <= planned <= budget`
holds for an accepted plan. Invalid returned counts are flagged, never silently
clamped into successful writes. Previously valid counts remain reported; the run
cannot succeed. Multiple passes share one ledger. Diagnostic rereads issue no writes.

Free-space checks preserve max(1 GiB, 5% of volume capacity) and round required space
to filesystem allocation units. The remaining-file check is repeated before writes.
These are snapshots, not reservations against other processes. DiskPulse performs
no sparse shortcut, SetEndOfFile pre-extension, SetFileValidData or preallocation
beyond the authorized logical size. Writes grow EOF sequentially; filesystem
allocation granularity/journaling and SSD internal amplification are outside the
application-data ledger. Application writes are not physical NAND-write accounting.

## Ownership and the read-only reopen transition

Verification reuses the audited ancestor-directory pins, native drive mapping,
volume-GUID checks, alignment helpers, space reserve and exact cleanup probe.
Creation uses a generated unique name, CREATE_NEW, NO_BUFFERING, OPEN_REPARSE_POINT
and DELETE_ON_CLOSE. Collisions select another generated name and never open the
existing file. Reparse, directory, compressed, encrypted, sparse and multiply linked
files are rejected. Full FILE_ID_INFO (volume serial plus 128-bit file ID), expected
length and target volume are checked throughout the run.

The production file module is the only holder of verification data handles. No raw
storage handle is returned to the engine. Target qualification lives in the
metadata-only module and uses access-0 device/volume opens and query IOCTLs.

| Handle | Access | Sharing / creation |
| --- | --- | --- |
| Initial writer | GENERIC_READ + GENERIC_WRITE + DELETE | CREATE_NEW; FILE_SHARE_READ only; NO_BUFFERING and DELETE_ON_CLOSE |
| Persistent guard | GENERIC_READ only | DuplicateHandle of the original file object; options 0, not DUPLICATE_SAME_ACCESS |
| Verification reader | GENERIC_READ only | ReOpenFile on the guard; NO_BUFFERING + OPEN_REPARSE_POINT; shares read/write/delete |

The guard retains the **same original file object** and its deny-write/delete
sharing after the writer handle closes, while the guard's granted handle rights
are read-only. The fresh reader must advertise full sharing to coexist with that
original object's recorded read/write/delete access. The guard still prevents
another write/delete open. This is not a close-all/name-reopen gap: ReOpenFile uses
the guarded object, and file ID, length, volume and alignment are checked again.
No write-capable data handle remains during verification reads. Benchmark files
retain their existing sharing-0 policy; only this explicitly documented verification
lifecycle permits read sharing for safe reopening.

The empty-file `verify_guard` integration test proves competing write/delete opens
remain rejected after closing the writer, then proves read-only reopening and
cleanup. Native-call mocks check exact access/sharing/disposition flags and assert
the writer is closed before ReOpenFile/ReadFile. Real small-file integration also
passed this transition. Unsupported driver/filesystem behavior fails closed; there
is no cached-read, path-reopen or sharing downgrade fallback.

Cleanup closes the reader/writer and then the guard; deletion remains attached to
the created object. No DeleteFile/path-based deletion is used. Exact FILE_NOT_FOUND
is required while ancestor pins remain held. Cleanup failure is separate from the
primary result and returns 4. The report contains the original volume-GUID path if
cleanup is unverified, which remains useful after drive-letter changes. It is a
historical owned path, not authorization to delete a later replacement at that name.
No broad directory cleanup, auto-repair, persistent-file or restart-resume mode exists.

The design uses the documented contracts for
[DuplicateHandle](https://learn.microsoft.com/windows/win32/api/handleapi/nf-handleapi-duplicatehandle),
[ReOpenFile](https://learn.microsoft.com/windows/win32/api/winbase/nf-winbase-reopenfile)
and [CreateFileW](https://learn.microsoft.com/windows/win32/api/fileapi/nf-fileapi-createfilew).

## Pattern-generator version 1

All arithmetic below is unsigned modulo 2^64. Right shifts are logical. No C library
rand(), host byte order, block-generation order or cryptographic dependency is used.
The xor-shift/multiply avalanche mixer uses odd multipliers; each operation is
invertible over a 64-bit word. The counter/domain composition is implemented
independently in `src/integrity_pattern.c`.

```text
mix(x):
    x = (x XOR (x >> 30)) * 0xbf58476d1ce4e5b9
    x = (x XOR (x >> 27)) * 0x94d049bb133111eb
    return x XOR (x >> 31)

key = mix(seed XOR 0x44504c5356500001)
      XOR mix(pass * 0xd1b54a32d192ed03)
lane = floor(absolute_file_byte_offset / 8)
word = mix((lane * 0x9e3779b97f4a7c15) XOR key)
byte = (word >> (8 * (absolute_file_byte_offset mod 8))) AND 255
```

Passes are numbered from 1. The domain constant identifies pattern v1; other
versions are rejected rather than silently using a different construction. For a
fixed seed/pass, distinct lanes produce distinct 64-bit words. At the same lane,
distinct supported pass numbers also produce different words. This provides
offset/pass-dependent nontrivial data, not adversarial authentication or encryption.
Different seeds are not promised to give collision-free files. A generated seed is
reported for reproducibility and is not cryptographically random.

Known-answer bytes, derived independently with exact integer arithmetic:

| Seed | Pass | Offset | Expected hex bytes |
| --- | ---: | ---: | --- |
| 0 | 1 | 0 | cbd3ec703d25a14ab05e3fc153eb5608accc7f5c7a4f91a6fed7e185853132ce |
| 12345 | 3 | 4096 | 3baf62dfc777717797122335c3f023de645a81049f4fb841194414b25a7eb58f |
| 18446744073709551615 | 8 | 7 | 5f2f8917912919ad71180111ffe497aadaaffa6d24d699b195 |
| 12345 | 1 | 9007199254740992 | 5081e052f695a9ea497d6188ba4105ed |

The tests also generate chunks out of order and across lane/block boundaries.
Pattern mixing is non-cryptographic; no cryptographic-strength or comprehensive
statistical-suite certification is claimed.

## Comparison, diagnostics and accounting

Actual I/O data and regenerated expected data use separate aligned buffers. The
expected read buffer was not used to supply write data. Buffers are cleared at the
write/read boundary and before release. Every complete primary read is compared
with memcmp; a differing block is then examined byte by byte to count every differing
byte/bit and collect bounded samples. There is no whole-file-hash or sampling-only
shortcut. Partial reads leave their entire request unverified.

- Successfully read bytes count complete successful primary reads regardless of content.
- Compared bytes count primary data actually compared, including mismatching bytes.
- Matching + mismatched = compared.
- Unverified = requested size * passes - compared, including skipped passes and
  written/transferred data that was not fully compared.
- Mismatch records identify pass, file-relative block/first-byte offsets, byte/bit
  counts and at most eight expected/observed samples. There are at most 64 records;
  aggregate counts survive record truncation. Offsets are never physical disk LBAs.
- Optional diagnostic rereads have separate byte/request/error counters. A matching
  reread cannot increase primary verified coverage, clear the first mismatch or
  change it into success. A secondary cancellation/thermal/I/O failure is preserved
  separately while the original mismatch remains primary.

Primary work stops after the first I/O error (circuit-breaker limit 1) or mismatching
block. No write retries occur. Remaining passes are skipped. An attempted pass was
entered, even if setup/cancellation prevented creation. Completed passes reached
full writing, flush, reopen and full comparison; they can still fail on content or
final checks. Successful passes additionally matched all bytes and cleaned up.
Failed passes are attempted non-successes, including cancellation/thermal stops;
the pass outcome states why. Overall success also requires mandatory cleanup.

## Timing, monitoring and output

QPC measures write/read loop time, observed synchronous transfer latency, flush-step
time, generation time and primary comparison time. Transfer latency includes native
file validation and positioning. Loop time includes generation, comparison,
in-loop monitoring/progress and diagnostic rereads where applicable. Boundary
checks, flush/reopen and before/after SMART snapshots are outside loop throughput.
Throughput uses successful write bytes or primary returned read bytes, divided by
loop time, with 1,000,000 for MB/s and 1,048,576 for MiB/s. These are correctness-first
reference measurements, not substitutes for the benchmark profiles.
Failed-run timing fields can contain only completed intervals; do not interpret
them as complete performance scores, especially when timing itself failed.

Per-pass latency summaries use the existing bounded 4,097-bin histogram: exact
sample count/min/max, compensated mean and nearest-rank upper estimates for P50,
P95, P99 and P99.9. Bin width is at most 1.5625% plus QPC quantization. No per-pass
percentiles are averaged into a pooled percentile. Memory is bounded independently
of file size: two buffers (at most 32 MiB plus alignment padding), eight pass records,
bounded mismatch samples/statistics and a 1 MiB serialization buffer.

Before/after SMART snapshots compare all eight established fields, including exact
128-bit Data Units Read/Written. Changes may include background activity and are not
attributed exclusively to DiskPulse. Unchanged counters do not prove zero NAND wear.
Optional temperature polling uses the existing access-0, SMART-only target-verified
query. It checks both phases, stops at/above the limit, and stops if enabled monitoring
becomes unavailable. No controller setting is changed. Cancellation uses a token and
CancelSynchronousIo on the sole I/O worker, followed by joining it. A blocked call or
current CPU comparison can delay cancellation; forced worker termination is not used.

Text is human-readable; JSON preserves uint64 seeds/byte counts and 128-bit SMART
values as decimal strings. CSV is `section,index,field,value,unit`. Progress and
owned paths go to stderr; successful structured output omits temporary paths. Cleanup
failure may include the relevant owned path, potentially containing a chosen user
directory. No unrelated environment, credentials or device serials are exported.

| Exit | Meaning |
| --- | --- |
| 0 | Every expected byte in every requested pass matched, required phases and cleanup succeeded |
| 2 | Invalid arguments or insufficient/invalid write budget |
| 3 | Unsupported target |
| 4 | Setup, I/O, partial transfer, flush/reopen, identity/length, timing, monitoring, output or cleanup failure |
| 5 | Missing --confirm-write; no file created |
| 6 | Thermal stop / incomplete execution |
| 7 | Data mismatch, retained even after a matching reread |
| 130 | Cancellation before an earlier integrity failure took priority |

Inspect outcome, primary/secondary outcomes, per-pass status and cleanup fields.
Cleanup/output failure may override the process outcome while original mismatch
records remain. Output failure can prevent a usable report. A successful flush and
unbuffered reads cannot independently establish sudden-power-loss persistence.

## Limitations and validation scope

SSD FTL, wear leveling, overprovisioning, caching and live background I/O prevent this
file-level test from proving physical NAND coverage. A mismatch may originate in RAM,
CPU, PCIe, drivers, controller, firmware or NAND; the test cannot localize the component.
Success does not guarantee future reliability or data recovery. No power loss,
shutdown, cache disabling, volume dismount, raw write or hardware fault was simulated.

The supplied Phase 7.3 Sabrent scan results are owner-reported prior validation;
they were not rerun in Phase 8. Scan pacing is unchanged. Its observed throughput
near half the configured cap at some settings, suspected to involve Windows Sleep
granularity, is deferred to Phase 9 without altering its safety semantics.

See [AUDIT.md](AUDIT.md) for the source-operation inventory, tests, fixes, write ledger,
executable fingerprint and review archive. Passing tests is not proof of complete
security; independent source and conservative manual hardware review remain useful.
