#include "benchmark.h"
#include "test.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

static BOOL WINAPI ignore_control(DWORD event)
{
    return event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT;
}

static void collect_output(HANDLE pipe, char *output, size_t capacity, size_t *used)
{
    DWORD available;
    while (*used + 1 < capacity && PeekNamedPipe(pipe, NULL, 0, NULL, &available, NULL) && available != 0) {
        DWORD received;
        DWORD amount = available;
        if ((size_t)amount > capacity - *used - 1) {
            amount = (DWORD)(capacity - *used - 1);
        }
        if (!ReadFile(pipe, output + *used, amount, &received, NULL) || received == 0) {
            break;
        }
        *used += received;
        output[*used] = '\0';
    }
}

int main(void)
{
    wchar_t executable[512];
    wchar_t command[1024];
    wchar_t directory[260];
    wchar_t pattern[512];
    wchar_t *separator;
    HANDLE read_pipe = NULL, write_pipe = NULL;
    SECURITY_ATTRIBUTES security = {sizeof(security), NULL, TRUE};
    STARTUPINFOW startup = {0};
    PROCESS_INFORMATION process = {0};
    WIN32_FIND_DATAW found;
    HANDLE search;
    char output[8192] = {0};
    size_t used = 0;
    ULONGLONG deadline;
    DWORD code = 0;
    DWORD length;
    bool signalled = false;
    bool success = false;
    const char *bytes;
    uint64_t written = 0;
    unsigned long long submitted = 0, completions = 0;
    length = GetModuleFileNameW(NULL, executable, 512);
    CHECK(length != 0 && length < 512);
    separator = wcsrchr(executable, L'\\');
    CHECK(separator != NULL);
    separator[1] = L'\0';
    CHECK(wcslen(executable) + wcslen(L"diskpulse.exe") < 512);
    (void)swprintf(separator + 1, 512 - (size_t)(separator + 1 - executable), L"%ls", L"diskpulse.exe");
    length = GetCurrentDirectoryW(260, directory);
    CHECK(length >= 3 && length < 260);
    CHECK(swprintf(command, 1024, L"\"%ls\" --drive %lc --size 1M --duration 5 --warmup 0 "
        L"--profile rnd4k-q32t1 --read-only --write-budget 1M --confirm-writes", executable, directory[0]) > 0);
    CHECK(CreatePipe(&read_pipe, &write_pipe, &security, 0));
    if (!SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0)) {
        goto cleanup;
    }
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdOutput = write_pipe;
    startup.hStdError = write_pipe;
    /* A hidden, separate console prevents the test's CTRL+C from reaching the
     * developer's terminal or other applications. Only our child is targeted. */
    if (!CreateProcessW(executable, command, NULL, NULL, TRUE, CREATE_NEW_CONSOLE,
                         NULL, directory, &startup, &process)) {
        goto cleanup;
    }
    (void)CloseHandle(write_pipe);
    write_pipe = NULL;
    deadline = GetTickCount64() + 10000;
    while (GetTickCount64() < deadline && WaitForSingleObject(process.hProcess, 10) == WAIT_TIMEOUT) {
        collect_output(read_pipe, output, sizeof(output), &used);
        if (strstr(output, "Preparation completed: 1048576 bytes written.") != NULL) {
            (void)FreeConsole(); /* Detach this test process only. */
            if (AttachConsole(process.dwProcessId)) {
                if (SetConsoleCtrlHandler(ignore_control, TRUE)) {
                    Sleep(50);
                    signalled = GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0) != FALSE;
                }
            }
            break;
        }
    }
    /* Even on a test failure the child is bounded by its 1 MiB write budget and
     * five-second read duration. Join it before releasing capture resources. */
    (void)WaitForSingleObject(process.hProcess, INFINITE);
    collect_output(read_pipe, output, sizeof(output), &used);
    (void)GetExitCodeProcess(process.hProcess, &code);
    bytes = strstr(output, "Writes completed: ");
    if (bytes != NULL) {
        written = (uint64_t)strtoull(bytes + strlen("Writes completed: "), NULL, 10);
    }
    bytes = strstr(output, "IOCP: submitted ");
    if (bytes != NULL) {
        (void)sscanf(bytes, "IOCP: submitted %llu; completions %llu", &submitted, &completions);
    }
    (void)swprintf(pattern, 512, L"%ls\\DiskPulse-%08lx-*.tmp", directory, (unsigned long)process.dwProcessId);
    search = FindFirstFileW(pattern, &found);
    success = signalled && code == DP_EXIT_CANCELLED && written == DP_MIB && submitted != 0 && submitted == completions &&
        strstr(output, "Cleanup: verified") != NULL &&
        strstr(output, "Temporary file: ") != NULL &&
        strstr(output, "Creation mode: CREATE_NEW; delete-on-close: enabled") != NULL &&
        strstr(output, "drained: yes") != NULL &&
        search == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND;
    if (search != INVALID_HANDLE_VALUE) {
        (void)FindClose(search);
    }
cleanup:
    if (!success) {
        (void)fprintf(stderr, "Console cancellation test failed: signalled=%d, exit=%lu\n%s\n",
            signalled ? 1 : 0, (unsigned long)code, output);
    }
    (void)FreeConsole();
    if (process.hThread != NULL) { (void)CloseHandle(process.hThread); }
    if (process.hProcess != NULL) { (void)CloseHandle(process.hProcess); }
    if (read_pipe != NULL) { (void)CloseHandle(read_pipe); }
    if (write_pipe != NULL) { (void)CloseHandle(write_pipe); }
    (void)printf("CONSOLE_TEST_BYTES_WRITTEN=%" PRIu64 "\n", written);
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
