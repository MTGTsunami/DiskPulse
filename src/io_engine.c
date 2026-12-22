#include "io_engine.h"
#include "utils.h"
#include "benchmark.h"
#include "disk_info.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

bool dp_offsets_init(dp_offsets *offsets, uint64_t file_size, uint64_t block_size,
                     uint64_t alignment, dp_access_pattern pattern, uint64_t seed)
{
    dp_offsets initialized = {0};
    if (offsets == NULL || block_size == 0 || file_size < block_size ||
        !dp_is_aligned(block_size, alignment) || file_size % block_size != 0 ||
        (pattern != DP_ACCESS_SEQUENTIAL && pattern != DP_ACCESS_RANDOM)) {
        return false;
    }
    initialized.block_count = file_size / block_size;
    initialized.block_size = block_size;
    initialized.random_state = seed;
    initialized.pattern = pattern;
    *offsets = initialized;
    return true;
}

bool dp_offsets_next(dp_offsets *offsets, uint64_t *offset)
{
    uint64_t index;
    if (offsets == NULL || offset == NULL || offsets->block_count == 0 ||
        offsets->block_size == 0) {
        return false;
    }
    if (offsets->pattern == DP_ACCESS_SEQUENTIAL) {
        index = offsets->next_block;
        offsets->next_block = index == offsets->block_count - 1 ? 0 : index + 1;
    } else if (offsets->pattern == DP_ACCESS_RANDOM) {
        uint64_t random;
        /* Rejection sampling removes modulo bias for non-power-of-two files. */
        uint64_t threshold = (UINT64_C(0) - offsets->block_count) % offsets->block_count;
        do {
            random = dp_random_next(&offsets->random_state);
        } while (random < threshold);
        index = random % offsets->block_count;
    } else {
        return false;
    }
    return index < offsets->block_count && dp_u64_multiply(index, offsets->block_size, offset);
}

bool dp_io_engine_available(void)
{
    return true;
}

static bool io_error(char *error, size_t size, const char *operation, DWORD code)
{
    if (error != NULL && size != 0) {
        (void)snprintf(error, size, "%s (Win32 error %lu).", operation, (unsigned long)code);
    }
    return false;
}

void dp_cancel_request(dp_cancel *cancel)
{
    if (cancel != NULL) {
        (void)InterlockedExchange(&cancel->requested, 1);
    }
}

bool dp_cancelled(dp_cancel *cancel)
{
    return cancel != NULL && InterlockedCompareExchange(&cancel->requested, 0, 0) != 0;
}

bool dp_write_reserve(dp_write_accounting *writes, uint64_t bytes)
{
    if (writes == NULL || bytes == 0 || writes->reserved > writes->limit ||
        bytes > writes->limit - writes->reserved) {
        return false;
    }
    writes->reserved += bytes; /* Never refund failed/partial writes. */
    return true;
}

bool dp_write_complete(dp_write_accounting *writes, uint64_t *phase_bytes, uint64_t bytes, uint64_t requested)
{
    uint64_t phase_total;
    if (writes == NULL || phase_bytes == NULL || bytes > requested || writes->completed > writes->reserved ||
        bytes > writes->reserved - writes->completed || !dp_u64_add(*phase_bytes, bytes, &phase_total)) { return false; }
    writes->completed += bytes;
    *phase_bytes = phase_total;
    return true;
}

bool dp_space_sufficient(uint64_t available, uint64_t total, uint64_t required)
{
    uint64_t reserve = total / 20 + (total % 20 != 0 ? 1 : 0);
    if (reserve < DP_FREE_SPACE_RESERVE) {
        reserve = DP_FREE_SPACE_RESERVE;
    }
    return total != 0 && available <= total && available >= reserve && required <= available - reserve;
}

bool dp_alignment_resolve(uint32_t logical, uint32_t physical, uint32_t mask,
                          dp_alignment *alignment)
{
    uint64_t address_alignment = (uint64_t)mask + 1;
    if (alignment == NULL || logical < 512 || physical < logical ||
        !dp_is_power_of_two(logical) || !dp_is_power_of_two(physical) ||
        !dp_is_power_of_two(address_alignment) || physical > DP_MIB || address_alignment > DP_MIB) {
        return false;
    }
    alignment->logical_sector = logical;
    alignment->physical_sector = physical;
    alignment->request_alignment = physical;
    alignment->buffer_alignment = address_alignment > physical ? address_alignment : physical;
    return true;
}

bool dp_io_request_valid(const dp_alignment *alignment, uintptr_t address,
                          uint64_t offset, uint64_t length, uint64_t file_size)
{
    return alignment != NULL && address != 0 && length != 0 && length <= MAXDWORD &&
        dp_is_aligned((uint64_t)address, alignment->buffer_alignment) &&
        dp_is_aligned(offset, alignment->request_alignment) &&
        dp_is_aligned(length, alignment->request_alignment) &&
        offset <= file_size && length <= file_size - offset;
}

bool dp_duration_ticks(uint64_t frequency, uint32_t seconds, uint64_t *ticks)
{
    return frequency != 0 && dp_u64_multiply(frequency, seconds, ticks);
}

bool dp_io_completion_valid(bool succeeded, uint32_t requested, uint32_t completed)
{
    return succeeded && requested != 0 && requested == completed;
}

void dp_fill_data(void *buffer, size_t length, uint64_t *state)
{
    unsigned char *bytes = buffer;
    size_t offset = 0;
    while (offset < length) {
        uint64_t value = dp_random_next(state);
        size_t chunk = length - offset < sizeof(value) ? length - offset : sizeof(value);
        memcpy(bytes + offset, &value, chunk);
        offset += chunk;
    }
}

static bool counter(uint64_t *ticks)
{
    LARGE_INTEGER value;
    if (!QueryPerformanceCounter(&value) || value.QuadPart < 0) {
        return false;
    }
    *ticks = (uint64_t)value.QuadPart;
    return true;
}

bool dp_volume_path_matches(const wchar_t *volume, const wchar_t *path)
{
    size_t length;
    if (volume == NULL || path == NULL || (length = wcslen(volume)) != 49 ||
        wcsncmp(volume, L"\\\\?\\Volume{", 11) != 0 || volume[47] != L'}' || volume[48] != L'\\' ||
        wcslen(path) <= length) {
        return false;
    }
    return CompareStringOrdinal(volume, (int)length, path, (int)length, TRUE) == CSTR_EQUAL;
}

bool dp_io_verify_target(dp_io_session *session, char *error, size_t error_size)
{
    wchar_t final_path[640];
    wchar_t current_volume[64];
    wchar_t root[] = L"C:\\";
    FILE_ID_INFO identity;
    DWORD length;
    root[0] = session->requested_drive;
    length = GetFinalPathNameByHandleW(session->file, final_path, 640, FILE_NAME_NORMALIZED | VOLUME_NAME_GUID);
    if (length == 0 || length >= 640 ||
        !GetFileInformationByHandleEx(session->file, FileIdInfo, &identity, sizeof(identity)) ||
        !GetVolumeNameForVolumeMountPointW(root, current_volume, 64)) {
        return io_error(error, error_size, "Cannot verify actual file volume", GetLastError());
    }
    if (!dp_volume_path_matches(session->volume, final_path) ||
        CompareStringOrdinal(session->volume, -1, current_volume, -1, TRUE) != CSTR_EQUAL ||
        identity.VolumeSerialNumber != session->volume_serial) {
        return io_error(error, error_size, "Requested target volume and actual file volume mismatch", ERROR_NOT_SAME_DEVICE);
    }
    /* A DOS path is convenient for the user; the canonical GUID path remains
     * the identity used by all safety checks and cleanup verification. */
    length = GetFinalPathNameByHandleW(session->file, session->absolute_path, 640,
                                     FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (length == 0 || length >= 640) {
        (void)swprintf(session->absolute_path, 640, L"%ls", final_path);
    }
    return true;
}

bool dp_cleanup_probe(const wchar_t *path, DWORD *error)
{
    DWORD attributes = GetFileAttributesW(path);
    DWORD code = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_FILE_EXISTS;
    if (error != NULL) { *error = code; }
    /* PATH_NOT_FOUND and ACCESS_DENIED cannot establish that the file is gone. */
    return attributes == INVALID_FILE_ATTRIBUTES && code == ERROR_FILE_NOT_FOUND;
}

static bool lock_directory(dp_io_session *session, const dp_config *config,
                            char *error, size_t error_size)
{
    wchar_t selected[260];
    wchar_t root[] = L"C:\\";
    wchar_t volume[64];
    wchar_t dos_name[] = L"C:";
    wchar_t mapping[512];
    size_t length;
    size_t index;
    UINT type;
    root[0] = config->drive;
    dos_name[0] = config->drive;
    if (!QueryDosDeviceW(dos_name, mapping, 512) || !dp_native_volume_mapping(mapping)) {
        return io_error(error, error_size, "Substituted or non-native drive mapping is unsupported", ERROR_NOT_SUPPORTED);
    }
    type = GetDriveTypeW(root);
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) {
        return io_error(error, error_size, "Only local fixed/removable volumes are supported", ERROR_NOT_SUPPORTED);
    }
    if (config->directory[0] != L'\0') {
        (void)swprintf(selected, 260, L"%ls", config->directory);
    } else {
        DWORD count = GetCurrentDirectoryW(260, selected);
        if (count == 0 || count >= 260 || !dp_directory_syntax(selected, config->drive)) {
            count = GetTempPathW(260, selected);
            if (count == 0 || count >= 260 || !dp_directory_syntax(selected, config->drive)) {
                return io_error(error, error_size,
                    "Choose an existing directory on the selected drive with --directory", ERROR_BAD_PATHNAME);
            }
        }
    }
    if (!dp_directory_syntax(selected, config->drive) ||
        !GetVolumeNameForVolumeMountPointW(root, volume, 64)) {
        return io_error(error, error_size, "Cannot resolve a local volume and safe directory", ERROR_BAD_PATHNAME);
    }
    (void)swprintf(session->volume, 64, L"%ls", volume);
    session->requested_drive = config->drive;
    length = wcslen(selected);
    if (length > 3 && selected[length - 1] == L'\\') {
        selected[--length] = L'\0';
    }
    /* Pin every ancestor against rename, deletion and reparse mutation. Use a
     * volume GUID so changing a drive-letter mapping cannot redirect creation. */
    for (index = 3; index <= length; ++index) {
        BY_HANDLE_FILE_INFORMATION info;
        HANDLE directory;
        wchar_t saved;
        if (index != 3 && index != length && selected[index] != L'\\') {
            continue;
        }
        if (session->directory_count == 64) {
            return io_error(error, error_size, "Directory nesting exceeds safety limit", ERROR_BAD_PATHNAME);
        }
        saved = selected[index];
        selected[index] = L'\0';
        (void)swprintf(session->directory, 512, L"%ls%ls", volume, selected + 3);
        selected[index] = saved;
        directory = dp_open_pinned_directory(session->directory);
        if (directory == INVALID_HANDLE_VALUE) {
            return io_error(error, error_size, "Cannot pin benchmark directory", GetLastError());
        }
        session->directories[session->directory_count++] = directory;
        if (session->directory_count == 1) {
            FILE_ID_INFO identity;
            if (!GetFileInformationByHandleEx(directory, FileIdInfo, &identity, sizeof(identity))) {
                return io_error(error, error_size, "Cannot identify selected volume root", GetLastError());
            }
            session->volume_serial = identity.VolumeSerialNumber;
        }
        if (!GetFileInformationByHandle(directory, &info)) {
            return io_error(error, error_size, "Cannot inspect benchmark directory", GetLastError());
        }
        if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            return io_error(error, error_size, "Reparse points and mount-point directories are not allowed", ERROR_NOT_SUPPORTED);
        }
    }
    return true;
}

bool dp_native_volume_mapping(const wchar_t *mapping)
{
    return mapping != NULL && wcsncmp(mapping, L"\\Device\\HarddiskVolume", 22) == 0;
}

HANDLE dp_open_pinned_directory(const wchar_t *path)
{
    /* Attribute-only opens do not reliably participate in share-access checks.
     * LIST_DIRECTORY adds read data access so deny-write/delete sharing applies. */
    return CreateFileW(path, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
        NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
}

static bool check_space(dp_io_session *session, uint64_t remaining, char *error, size_t error_size)
{
    ULARGE_INTEGER available, total, free_bytes;
    uint64_t required;
    if (!dp_align_up(remaining, session->cluster_size, &required) ||
        !GetDiskFreeSpaceExW(session->directory, &available, &total, &free_bytes)) {
        return io_error(error, error_size, "Cannot check available disk space", GetLastError());
    }
    if (!dp_space_sufficient(available.QuadPart, total.QuadPart, required)) {
        return io_error(error, error_size, "Free-space reserve would be violated", ERROR_DISK_FULL);
    }
    return true;
}

bool dp_io_pin_directory(dp_io_session *session, const dp_config *config, char *error, size_t error_size)
{ return lock_directory(session,config,error,error_size); }
bool dp_io_check_space(dp_io_session *session, uint64_t remaining, char *error, size_t error_size)
{ return check_space(session,remaining,error,error_size); }

bool dp_io_open(dp_io_session *session, const dp_config *config, dp_cancel *cancel,
                char *error, size_t error_size)
{
    static volatile LONG sequence;
    LARGE_INTEGER frequency;
    uint32_t logical, physical, mask;
    DWORD sectors, bytes, free_clusters, clusters;
    uint64_t allocation_size, address;
    uint64_t nonce;
    unsigned int attempt;
    BY_HANDLE_FILE_INFORMATION info;
    if (session == NULL) {
        return io_error(error, error_size, "Missing session", ERROR_INVALID_PARAMETER);
    }
    memset(session, 0, sizeof(*session));
    session->file = INVALID_HANDLE_VALUE;
    session->cancel = cancel;
    if (!dp_config_validate(config, error, error_size)) {
        return false;
    }
    if (!config->confirm_writes || config->threads != 1 ||
        (config->synchronous && config->queue_depth != 1)) {
        return io_error(error, error_size, "T1 and write confirmation are required; --sync requires QD1", ERROR_NOT_SUPPORTED);
    }
    if (dp_cancelled(cancel)) {
        return io_error(error, error_size, "Cancelled before opening file", ERROR_OPERATION_ABORTED);
    }
    session->writes.limit = config->write_budget;
    session->file_size = config->file_size;
    session->block_size = config->block_size;
    session->pattern = config->pattern;
    session->queue_depth = config->queue_depth;
    session->threads = config->threads;
    session->asynchronous = !config->synchronous;
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0 || !counter(&nonce)) {
        return io_error(error, error_size, "QPC unavailable", ERROR_NOT_SUPPORTED);
    }
    session->qpc_frequency = (uint64_t)frequency.QuadPart;
    if (!lock_directory(session, config, error, error_size)) {
        return false;
    }
    if (!GetDiskFreeSpaceW(session->volume, &sectors, &bytes, &free_clusters, &clusters) ||
        !dp_u64_multiply(sectors, bytes, &session->cluster_size) || session->cluster_size == 0) {
        return io_error(error, error_size, "Cannot query filesystem allocation size", GetLastError());
    }
    if (!check_space(session, session->file_size, error, error_size)) {
        return false;
    }
    for (attempt = 0; attempt < 64; ++attempt) {
        DWORD flags = FILE_ATTRIBUTE_NORMAL | FILE_FLAG_NO_BUFFERING |
            FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OPEN_REPARSE_POINT;
        unsigned long serial = (unsigned long)(DWORD)InterlockedIncrement(&sequence);
        const wchar_t *separator = session->directory[wcslen(session->directory) - 1] == L'\\' ? L"" : L"\\";
        int length = swprintf(session->path, 640, L"%ls%lsDiskPulse-%08lx-%016llx-%08lx.tmp",
            session->directory, separator, (unsigned long)GetCurrentProcessId(), (unsigned long long)nonce, serial);
        if (length < 0 || length >= 640) {
            return io_error(error, error_size, "Benchmark path too long", ERROR_FILENAME_EXCED_RANGE);
        }
        if (config->write_through) {
            flags |= FILE_FLAG_WRITE_THROUGH;
        }
        if (session->asynchronous) { flags |= FILE_FLAG_OVERLAPPED; }
        session->file = CreateFileW(session->path, GENERIC_READ | GENERIC_WRITE | DELETE,
            0, NULL, CREATE_NEW, flags, NULL);
        if (session->file != INVALID_HANDLE_VALUE) {
            session->created = true;
            break;
        }
        if (GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS) {
            return io_error(error, error_size, "Cannot create owned temporary file", GetLastError());
        }
    }
    if (session->file == INVALID_HANDLE_VALUE) {
        return io_error(error, error_size, "Temporary name collisions", ERROR_FILE_EXISTS);
    }
    if (!dp_io_verify_target(session, error, error_size)) {
        return false;
    }
    if (!GetFileInformationByHandle(session->file, &info) || GetFileType(session->file) != FILE_TYPE_DISK ||
        info.nNumberOfLinks != 1 || (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT |
        FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_COMPRESSED | FILE_ATTRIBUTE_ENCRYPTED | FILE_ATTRIBUTE_SPARSE_FILE)) != 0) {
        return io_error(error, error_size, "Unsupported temporary file attributes", ERROR_NOT_SUPPORTED);
    }
    if (!dp_file_alignment(session->file, &logical, &physical, &mask) ||
        !dp_alignment_resolve(logical, physical, mask, &session->alignment)) {
        return io_error(error, error_size, "Cannot establish unbuffered storage alignment", ERROR_NOT_SUPPORTED);
    }
    if (!dp_is_aligned(session->block_size, session->alignment.request_alignment)) {
        return io_error(error, error_size, "Block size does not satisfy device alignment", ERROR_INVALID_PARAMETER);
    }
    if (!dp_u64_add(session->block_size, session->alignment.buffer_alignment - 1, &allocation_size)) {
        return io_error(error, error_size, "Buffer size overflow", ERROR_ARITHMETIC_OVERFLOW);
    }
    session->allocation = VirtualAlloc(NULL, (SIZE_T)allocation_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (session->allocation == NULL ||
        !dp_align_up((uint64_t)(uintptr_t)session->allocation, session->alignment.buffer_alignment, &address)) {
        return io_error(error, error_size, "Cannot allocate aligned buffer", ERROR_NOT_ENOUGH_MEMORY);
    }
    session->buffer = (unsigned char *)(uintptr_t)address;
    session->sync_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (session->sync_event == NULL) {
        return io_error(error, error_size, "Cannot allocate preparation completion event", GetLastError());
    }
    if (session->asynchronous) {
        session->sync_request = calloc(1, sizeof(*session->sync_request));
        if (session->sync_request == NULL) {
            return io_error(error, error_size, "Cannot allocate preparation request", ERROR_NOT_ENOUGH_MEMORY);
        }
    }
    return true;
}

static bool transfer(dp_io_session *session, bool write, uint64_t offset, uint64_t *latency,
                      uint64_t *phase_written, char *error, size_t error_size)
{
    OVERLAPPED *overlapped = session->sync_request;
    DWORD completed = 0;
    DWORD code;
    BOOL success;
    bool valid_time;
    uint64_t start, end;
    if (!dp_io_request_valid(&session->alignment, (uintptr_t)session->buffer, offset,
                              session->block_size, session->file_size)) {
        return io_error(error, error_size, "Invalid unbuffered request", ERROR_INVALID_PARAMETER);
    }
    if (dp_cancelled(session->cancel)) {
        return io_error(error, error_size, "Cancelled before request", ERROR_OPERATION_ABORTED);
    }
    if (write && !dp_write_reserve(&session->writes, session->block_size)) {
        return io_error(error, error_size, "Write budget exhausted", ERROR_DISK_FULL);
    }
    if (!counter(&start)) {
        return io_error(error, error_size, "QPC failed before request", ERROR_INVALID_DATA);
    }
    if (session->asynchronous) {
        memset(overlapped, 0, sizeof(*overlapped));
        overlapped->Offset = (DWORD)offset;
        overlapped->OffsetHigh = (DWORD)(offset >> 32);
        /* Preparation waits on a private event. Its low bit suppresses IOCP
         * packets; measured asynchronous requests instead use the IOCP path. */
        overlapped->hEvent = (HANDLE)((uintptr_t)session->sync_event | (uintptr_t)1);
        if (!ResetEvent(session->sync_event)) { return io_error(error, error_size, "Cannot reset preparation event", GetLastError()); }
    }
    if (!session->asynchronous) {
        LARGE_INTEGER position;
        position.QuadPart = (LONGLONG)offset;
        if (!SetFilePointerEx(session->file, position, NULL, FILE_BEGIN)) {
            return io_error(error, error_size, "File positioning failed", GetLastError());
        }
    }
    if (write) {
        success = WriteFile(session->file, session->buffer, (DWORD)session->block_size, &completed,
                            overlapped);
    } else {
        success = ReadFile(session->file, session->buffer, (DWORD)session->block_size, &completed,
                           overlapped);
    }
    code = success ? ERROR_SUCCESS : GetLastError();
    if (!success && code == ERROR_IO_PENDING) {
        DWORD wait_error = ERROR_SUCCESS;
        session->outstanding = 1;
        for (;;) {
            DWORD wait;
            if (dp_cancelled(session->cancel)) { (void)CancelIoEx(session->file, overlapped); }
            wait = WaitForSingleObject(session->sync_event, 20);
            if (wait == WAIT_OBJECT_0) { break; }
            if (wait != WAIT_TIMEOUT) {
                wait_error = GetLastError();
                session->poisoned = true;
                (void)CancelIoEx(session->file, overlapped);
                break;
            }
        }
        success = GetOverlappedResult(session->file, overlapped, &completed, TRUE);
        code = success ? ERROR_SUCCESS : GetLastError();
        if (!success && (code == ERROR_IO_INCOMPLETE || code == ERROR_INVALID_HANDLE || code == ERROR_INVALID_PARAMETER)) {
            session->poisoned = true;
            return io_error(error, error_size, "Cannot establish preparation completion; retaining live resources", code);
        }
        session->outstanding = 0;
        if (wait_error != ERROR_SUCCESS) { success = FALSE; code = wait_error; }
    }
    valid_time = counter(&end) && end >= start;
    /* Completion has been received: no operation can still own the buffer.
     * Count reported partial writes, but never include them as successful I/O. */
    if (write) {
        if (!dp_write_complete(&session->writes, phase_written, completed, session->block_size)) {
            return io_error(error, error_size, "Invalid write completion count", ERROR_INVALID_DATA);
        }
    }
    if (!valid_time) {
        return io_error(error, error_size, "Invalid QPC request interval", ERROR_INVALID_DATA);
    }
    *latency = end - start;
    if (!dp_io_completion_valid(success != FALSE, (uint32_t)session->block_size, completed)) {
        return io_error(error, error_size, success ? "Incomplete I/O; measurement stopped" : "I/O failed",
                        success ? ERROR_HANDLE_EOF : code);
    }
    return true;
}

bool dp_io_prepare(dp_io_session *session, char *error, size_t error_size)
{
    uint64_t offset;
    uint64_t state = UINT64_C(0xd15c202600000001);
    LARGE_INTEGER size;
    if (session->file == INVALID_HANDLE_VALUE || session->buffer == NULL || session->prepared) {
        return io_error(error, error_size, "Invalid preparation state", ERROR_INVALID_PARAMETER);
    }
    if (!dp_io_verify_target(session, error, error_size)) {
        return false;
    }
    for (offset = 0; offset < session->file_size; offset += session->block_size) {
        uint64_t latency;
        if (dp_cancelled(session->cancel)) {
            return io_error(error, error_size, "Cancelled during preparation", ERROR_OPERATION_ABORTED);
        }
        if (!check_space(session, session->file_size - offset, error, error_size)) {
            return false;
        }
        dp_fill_data(session->buffer, (size_t)session->block_size, &state);
        if (!transfer(session, true, offset, &latency, &session->writes.preparation, error, error_size)) {
            return false;
        }
    }
    if (!GetFileSizeEx(session->file, &size) || size.QuadPart < 0 || (uint64_t)size.QuadPart != session->file_size) {
        return io_error(error, error_size, "Initialized file size mismatch", ERROR_INVALID_DATA);
    }
    if (!FlushFileBuffers(session->file)) {
        return io_error(error, error_size, "Preparation flush failed", GetLastError());
    }
    session->prepared = true;
    return true;
}

bool dp_io_phase(dp_io_session *session, bool write, uint32_t seconds, bool measure,
                 dp_phase_result *result, char *error, size_t error_size)
{
    dp_statistics statistics = {0};
    dp_offsets offsets;
    uint64_t start, now, end, duration;
    bool ok = true;
    uint64_t state = UINT64_C(0xd15c202600000002);
    memset(result, 0, sizeof(*result));
    result->stop = DP_STOP_ERROR;
    if (!session->prepared || session->asynchronous || session->buffer == NULL ||
        !dp_duration_ticks(session->qpc_frequency, seconds, &duration) ||
        !dp_offsets_init(&offsets, session->file_size, session->block_size,
            session->alignment.request_alignment, session->pattern, UINT64_C(0xd15c2026))) {
        return io_error(error, error_size, "Invalid phase state or duration", ERROR_INVALID_PARAMETER);
    }
    if (!dp_io_validate_phase(session, error, error_size)) {
        return false;
    }
    if (measure && !dp_statistics_init(&statistics, DP_STATISTICS_MAX_SAMPLES)) {
        return io_error(error, error_size, "Cannot allocate latency samples", ERROR_NOT_ENOUGH_MEMORY);
    }
    /* Seed data outside the timed region; writes reuse a nonzero random block. */
    if (write) {
        dp_fill_data(session->buffer, (size_t)session->block_size, &state);
    }
    if (!counter(&start)) {
        dp_statistics_destroy(&statistics);
        return io_error(error, error_size, "QPC failed at phase start", ERROR_INVALID_DATA);
    }
    result->stop = DP_STOP_DURATION;
    for (;;) {
        uint64_t offset, latency;
        if (dp_cancelled(session->cancel)) {
            result->stop = DP_STOP_CANCELLED;
            break;
        }
        if (!counter(&now) || now < start) {
            ok = io_error(error, error_size, "Invalid QPC measurement interval", ERROR_INVALID_DATA);
            break;
        }
        if (now - start >= duration) {
            break;
        }
        if (write && session->block_size > session->writes.limit - session->writes.reserved) {
            result->stop = DP_STOP_BUDGET;
            break;
        }
        if (measure && statistics.count == statistics.capacity) {
            result->stop = DP_STOP_SAMPLES;
            break;
        }
        if (!dp_offsets_next(&offsets, &offset) ||
            !transfer(session, write, offset, &latency,
                measure ? &session->writes.measurement : &session->writes.warmup, error, error_size)) {
            if (dp_cancelled(session->cancel)) {
                result->stop = DP_STOP_CANCELLED;
            } else {
                ok = false;
            }
            break;
        }
        if (measure && dp_statistics_record(&statistics, session->block_size, latency) != DP_STATISTICS_OK) {
            ok = io_error(error, error_size, "Statistics accounting failed", ERROR_INVALID_DATA);
            break;
        }
    }
    /* End before flushing, sorting and formatting. Include the final in-flight
     * synchronous request, even if it crosses the intended deadline. */
    if (!counter(&end) || end < start) {
        ok = io_error(error, error_size, "Invalid QPC phase end", ERROR_INVALID_DATA);
    } else if (measure && statistics.count != 0) {
        result->has_metrics = dp_statistics_summarize(&statistics, session->qpc_frequency, end - start, &result->metrics);
        if (!result->has_metrics) {
            ok = io_error(error, error_size, "Cannot summarize measurement", ERROR_INVALID_DATA);
        }
    }
    dp_statistics_destroy(&statistics);
    if (ok && write && result->stop != DP_STOP_CANCELLED && !FlushFileBuffers(session->file)) {
        ok = io_error(error, error_size, "Write phase flush failed", GetLastError());
    }
    if (!ok) {
        result->stop = dp_cancelled(session->cancel) ? DP_STOP_CANCELLED : DP_STOP_ERROR;
    }
    return ok;
}

bool dp_io_validate_phase(dp_io_session *session, char *error, size_t error_size)
{
    if (!session->prepared || session->outstanding != 0 || session->poisoned) {
        return io_error(error, error_size, "File is not prepared or I/O is still outstanding", ERROR_INVALID_PARAMETER);
    }
    return dp_io_verify_target(session, error, error_size) && check_space(session, 0, error, error_size);
}

bool dp_io_close(dp_io_session *session, char *error, size_t error_size)
{
    bool ok = true;
    if (session->outstanding != 0) {
        return io_error(error, error_size, "Refusing cleanup with outstanding I/O", ERROR_IO_INCOMPLETE);
    }
    free(session->sync_request);
    session->sync_request = NULL;
    if (session->completion_port != NULL) {
        if (!CloseHandle(session->completion_port)) {
            ok = io_error(error, error_size, "Completion port close failed", GetLastError());
        }
        session->completion_port = NULL;
    }
    if (session->sync_event != NULL) {
        (void)CloseHandle(session->sync_event);
        session->sync_event = NULL;
    }
    if (session->file != NULL && session->file != INVALID_HANDLE_VALUE) {
        /* DELETE_ON_CLOSE is tied to this handle, never to a later path lookup. */
        if (!CloseHandle(session->file)) {
            ok = io_error(error, error_size, "Temporary file close/cleanup failed", GetLastError());
        } else {
            session->file = INVALID_HANDLE_VALUE;
            if (session->created) {
                DWORD code = ERROR_FILE_EXISTS;
                unsigned int attempt;
                for (attempt = 0; attempt < 50; ++attempt) {
                    if (dp_cleanup_probe(session->path, &code)) {
                        session->cleanup_verified = true;
                        break;
                    }
                    if (code != ERROR_FILE_EXISTS && code != ERROR_ACCESS_DENIED) { break; }
                    Sleep(10);
                }
                if (!session->cleanup_verified) {
                    ok = io_error(error, error_size, "Temporary file cleanup could not be verified", code);
                }
            }
        }
    }
    if (session->allocation != NULL) {
        if (!VirtualFree(session->allocation, 0, MEM_RELEASE)) {
            ok = io_error(error, error_size, "Buffer release failed", GetLastError());
        }
        session->allocation = NULL;
        session->buffer = NULL;
    }
    while (session->directory_count != 0) {
        if (!CloseHandle(session->directories[--session->directory_count])) {
            ok = io_error(error, error_size, "Directory release failed", GetLastError());
        }
    }
    session->prepared = false;
    return ok;
}

const char *dp_stop_name(dp_stop_reason stop)
{
    switch (stop) {
    case DP_STOP_DURATION: return "duration";
    case DP_STOP_BUDGET: return "write budget";
    case DP_STOP_SAMPLES: return "statistics capacity";
    case DP_STOP_CANCELLED: return "cancelled";
    default: return "error";
    }
}
