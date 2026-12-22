#include "benchmark.h"
#include "utils.h"
#include "test.h"

int main(void)
{
    wchar_t base[260], path[512];
    HANDLE pin = INVALID_HANDLE_VALUE, challenger = INVALID_HANDLE_VALUE;
    bool created = false, success = false;
    DWORD count = GetCurrentDirectoryW(260, base);
    CHECK(count > 0 && count < 200);
    for (unsigned int attempt = 0; attempt < 32; ++attempt) {
        (void)swprintf(path, 512, L"%ls\\DiskPulse-audit-\u6e2c\u8a66-%lu-%llu-%u", base,
            (unsigned long)GetCurrentProcessId(), (unsigned long long)GetTickCount64(), attempt);
        if (CreateDirectoryW(path, NULL)) { created = true; break; }
        if (GetLastError() != ERROR_ALREADY_EXISTS) { break; }
    }
    CHECK(created);
    /* Reproduce the original attribute-only sharing gap on our own empty
     * directory; merely open/close a DELETE-capable handle, never use it. */
    pin = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (pin == INVALID_HANDLE_VALUE) { goto cleanup; }
    challenger = CreateFileW(path, DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    (void)printf("Attribute-only pin allowed DELETE handle: %s\n", challenger != INVALID_HANDLE_VALUE ? "yes" : "no");
    if (challenger != INVALID_HANDLE_VALUE) { (void)CloseHandle(challenger); challenger = INVALID_HANDLE_VALUE; }
    (void)CloseHandle(pin); pin = INVALID_HANDLE_VALUE;
    pin = dp_open_pinned_directory(path);
    if (pin == INVALID_HANDLE_VALUE) { goto cleanup; }
    challenger = CreateFileW(path, DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (challenger != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION) { goto cleanup; }
    challenger = CreateFileW(path, FILE_WRITE_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (challenger != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION) { goto cleanup; }
    success = true;
cleanup:
    if (challenger != INVALID_HANDLE_VALUE) { (void)CloseHandle(challenger); }
    if (pin != INVALID_HANDLE_VALUE) { (void)CloseHandle(pin); }
    /* Only this exclusively created, empty fixture directory is removed. */
    if (created && !RemoveDirectoryW(path)) { success = false; }
    CHECK(success);
    CHECK(!dp_native_volume_mapping(L"\\??\\E:\\substituted"));
    CHECK(!dp_native_volume_mapping(L"\\Device\\Mup\\server\\share"));
    CHECK(dp_native_volume_mapping(L"\\Device\\HarddiskVolume4"));
    (void)puts("AUDIT_FILESYSTEM_BYTES_WRITTEN=0");
    return EXIT_SUCCESS;
}
