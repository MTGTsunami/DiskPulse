/* Empty owned-file test of the reduced-rights guard and ReOpenFile transition.
 * No data WriteFile call occurs in this test. */
#include "test.h"
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    wchar_t directory[260],path[512];
    HANDLE writer=INVALID_HANDLE_VALUE,guard=NULL,reader=INVALID_HANDLE_VALUE,challenger=INVALID_HANDLE_VALUE;
    FILE_ID_INFO original,observed;
    DWORD count=GetCurrentDirectoryW(260,directory),code=0;
    bool ok=false,created=false;
    CHECK(count>0 && count<240);
    for (unsigned int index=0; index<32; ++index) {
        (void)swprintf(path,512,L"%ls\\DiskPulse-guard-%lu-%llu-%u.tmp",directory,(unsigned long)GetCurrentProcessId(),(unsigned long long)GetTickCount64(),index);
        writer=CreateFileW(path,GENERIC_READ|GENERIC_WRITE|DELETE,FILE_SHARE_READ,NULL,CREATE_NEW,
            FILE_FLAG_NO_BUFFERING|FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_DELETE_ON_CLOSE,NULL);
        if (writer!=INVALID_HANDLE_VALUE) { created=true; break; }
        if (GetLastError()!=ERROR_FILE_EXISTS && GetLastError()!=ERROR_ALREADY_EXISTS) { goto cleanup; }
    }
    if (!created || !GetFileInformationByHandleEx(writer,FileIdInfo,&original,sizeof(original))) { goto cleanup; }
    if (!DuplicateHandle(GetCurrentProcess(),writer,GetCurrentProcess(),&guard,GENERIC_READ,FALSE,0)) { goto cleanup; }
    if (!CloseHandle(writer)) { goto cleanup; } writer=INVALID_HANDLE_VALUE;
    challenger=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    if (challenger!=INVALID_HANDLE_VALUE || GetLastError()!=ERROR_SHARING_VIOLATION) { goto cleanup; }
    challenger=CreateFileW(path,DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    if (challenger!=INVALID_HANDLE_VALUE || GetLastError()!=ERROR_SHARING_VIOLATION) { goto cleanup; }
    reader=ReOpenFile(guard,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        FILE_FLAG_NO_BUFFERING|FILE_FLAG_OPEN_REPARSE_POINT);
    if (reader==INVALID_HANDLE_VALUE || !GetFileInformationByHandleEx(reader,FileIdInfo,&observed,sizeof(observed)) ||
        observed.VolumeSerialNumber!=original.VolumeSerialNumber || memcmp(&observed.FileId,&original.FileId,sizeof(original.FileId))!=0) { goto cleanup; }
    challenger=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    if (challenger!=INVALID_HANDLE_VALUE || GetLastError()!=ERROR_SHARING_VIOLATION) { goto cleanup; }
    ok=true;
cleanup:
    code=GetLastError();
    if (challenger!=INVALID_HANDLE_VALUE) { (void)CloseHandle(challenger); }
    if (reader!=INVALID_HANDLE_VALUE && !CloseHandle(reader)) { ok=false; }
    if (writer!=INVALID_HANDLE_VALUE && !CloseHandle(writer)) { ok=false; }
    if (guard!=NULL && !CloseHandle(guard)) { ok=false; }
    if (created && (GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES || GetLastError()!=ERROR_FILE_NOT_FOUND)) { ok=false; }
    (void)printf("GUARD_TRANSITION_OK=%s; LAST_ERROR=%lu; VERIFY_GUARD_DATA_WRITES=0\n",ok?"yes":"no",(unsigned long)code);
    CHECK(ok); return EXIT_SUCCESS;
}
