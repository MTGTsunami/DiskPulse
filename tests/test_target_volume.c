#include "benchmark.h"
#include "test.h"

#include <string.h>

int main(void)
{
    dp_config config;
    dp_io_session session = {0};
    dp_cancel cancel = {0};
    wchar_t directory[260], windows_directory[260], expected[64], saved_volume[64];
    wchar_t root[] = L"C:\\";
    char error[256] = {0};
    DWORD code;
    bool success = false;
    const wchar_t *guid = L"\\\\?\\Volume{12345678-1234-1234-1234-123456789abc}\\";
    CHECK(dp_volume_path_matches(guid, L"\\\\?\\Volume{12345678-1234-1234-1234-123456789ABC}\\file.tmp"));
    CHECK(!dp_volume_path_matches(guid, L"\\\\?\\Volume{22345678-1234-1234-1234-123456789abc}\\file.tmp"));
    CHECK(!dp_volume_path_matches(guid, guid));
    CHECK(!dp_volume_path_matches(L"C:\\", L"C:\\file.tmp"));
    CHECK(GetCurrentDirectoryW(260, directory) > 0);
    CHECK(GetWindowsDirectoryW(windows_directory, 260) > 0);
    dp_config_defaults(&config);
    config.drive = directory[0];
    config.file_size = DP_MIB;
    config.write_budget = DP_MIB;
    config.run_write = false;
    config.confirm_writes = true;
    (void)swprintf(config.directory, 260, L"%ls", directory);
    root[0] = config.drive;
    CHECK(GetVolumeNameForVolumeMountPointW(root, expected, 64));
    /* Move CWD away from the chosen directory (and to another volume on this
     * machine). The explicit --drive/--directory pair must remain authoritative. */
    CHECK(SetCurrentDirectoryW(windows_directory));
    if (!dp_io_open(&session, &config, &cancel, error, sizeof(error))) { goto cleanup; }
    if (wcscmp(session.volume, expected) != 0 || !session.created || session.absolute_path[0] == L'\0') {
        goto cleanup;
    }
    if (!dp_io_verify_target(&session, error, sizeof(error))) { goto cleanup; }
    (void)swprintf(saved_volume, 64, L"%ls", session.volume);
    session.volume[11] = session.volume[11] == L'0' ? L'1' : L'0';
    if (dp_io_verify_target(&session, error, sizeof(error)) || strstr(error, "mismatch") == NULL) {
        goto cleanup;
    }
    /* A mismatch is rejected before preparation can write any bytes. */
    if (dp_io_prepare(&session, error, sizeof(error)) || session.writes.reserved != 0) { goto cleanup; }
    (void)swprintf(session.volume, 64, L"%ls", saved_volume);
    if (dp_cleanup_probe(session.path, &code)) { goto cleanup; }
    if (!dp_io_close(&session, error, sizeof(error)) || !session.cleanup_verified) { goto cleanup; }
    if (!dp_cleanup_probe(session.path, &code)) { goto cleanup; }
    /* Probing an existing user directory must fail, never remove anything. */
    if (dp_cleanup_probe(directory, &code) || code != ERROR_FILE_EXISTS) { goto cleanup; }
    success = true;
cleanup:
    if (!dp_io_close(&session, error, sizeof(error))) { success = false; }
    if (!SetCurrentDirectoryW(directory)) { success = false; }
    if (!success) { (void)fprintf(stderr, "%s\n", error); }
    CHECK(success && session.cleanup_verified && session.writes.completed == 0);
    CHECK(dp_io_close(&session, error, sizeof(error))); /* Idempotent cleanup. */
    config.drive = directory[0] == L'C' ? L'D' : L'C';
    CHECK(!dp_io_open(&session, &config, &cancel, error, sizeof(error)));
    CHECK(!session.created && dp_io_close(&session, error, sizeof(error)));
    (void)puts("TARGET_VOLUME_BYTES_WRITTEN=0");
    return EXIT_SUCCESS;
}
