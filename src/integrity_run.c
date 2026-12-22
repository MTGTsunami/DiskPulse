#include "integrity.h"
#include "utils.h"
#include <fcntl.h>
#include <io.h>
#include <stdlib.h>

static dp_cancel verify_cancel;
typedef struct verify_run_context { dp_verify_options options; dp_verify_report *report; volatile LONG finished; } verify_run_context;
static BOOL WINAPI verify_console(DWORD event)
{
    if (event==CTRL_C_EVENT || event==CTRL_BREAK_EVENT) { dp_cancel_request(&verify_cancel); return TRUE; }
    return FALSE;
}
static DWORD WINAPI verify_worker(void *opaque)
{
    verify_run_context *c=opaque; dp_verify_backend backend;
    bool ready=dp_verify_native_backend(&backend,&verify_cancel);
    dp_verify_execute(&c->options,&backend,c->report);
    if (ready) { dp_verify_native_destroy(&backend); }
    (void)InterlockedExchange(&c->finished,1); return 0;
}
int dp_verify_run(const dp_verify_options *options)
{
    verify_run_context c={0}; uint64_t planned=0; HANDLE worker;
    c.options=*options;
    if (!options->seed_explicit) {
        FILETIME time; LARGE_INTEGER counter={0}; GetSystemTimeAsFileTime(&time); (void)QueryPerformanceCounter(&counter);
        uint64_t state=((uint64_t)time.dwHighDateTime<<32)|time.dwLowDateTime;
        state^=(uint64_t)counter.QuadPart^((uint64_t)GetCurrentProcessId()<<32); c.options.seed=dp_random_next(&state);
    }
    c.report=calloc(1,sizeof(*c.report)); if (c.report==NULL) { return DP_EXIT_IO; }
    (void)dp_verify_plan(&c.options,&planned);
    (void)fprintf(stderr,"DiskPulse verify: target %c:, %llu bytes x %u pass(es); planned writes %llu bytes; cumulative cap %llu bytes.\n"
        "Only newly owned temporary files are written. Read verification follows flushing and a read-only reopen.\n",
        (char)options->drive,(unsigned long long)options->size,options->passes,(unsigned long long)planned,(unsigned long long)options->max_write);
    if (!options->confirmed) { (void)fprintf(stderr,"--confirm-write is required; no test file will be created.\n"); }
    if (fflush(stderr)!=0 || ferror(stderr)) { free(c.report); return DP_EXIT_IO; }
    verify_cancel.requested=0;
    if (!SetConsoleCtrlHandler(NULL,FALSE) || !SetConsoleCtrlHandler(verify_console,TRUE)) { free(c.report); return DP_EXIT_IO; }
    worker=CreateThread(NULL,0,verify_worker,&c,0,NULL);
    if (worker==NULL) { (void)SetConsoleCtrlHandler(verify_console,FALSE); free(c.report); return DP_EXIT_IO; }
    for (;;) {
        DWORD waited=WaitForSingleObject(worker,20);
        if (waited==WAIT_OBJECT_0) { break; }
        if (waited==WAIT_FAILED) { dp_cancel_request(&verify_cancel); }
        if (dp_cancelled(&verify_cancel) && InterlockedCompareExchange(&c.finished,0,0)==0) { (void)CancelSynchronousIo(worker); }
    }
    if (!CloseHandle(worker)) {
        c.report->cleanup_verified=false; c.report->outcome=DP_VERIFY_CLEANUP; c.report->windows_error=GetLastError(); c.report->exit_code=4;
    }
    int result=c.report->exit_code;
    for (size_t i=0; i<c.options.passes; ++i) {
        const dp_verify_pass *p=&c.report->passes[i];
        if (p->created && !p->cleanup_verified) { (void)dp_fprint_path(stderr,"Cleanup not verified; owned temporary path: ",p->temporary_path); }
    }
    (void)fprintf(stderr,"Verify data writes: reserved=%llu attempted=%llu transferred=%llu successful=%llu; cleanup=%s\n",
        (unsigned long long)c.report->writes.reserved,(unsigned long long)c.report->writes.attempted,
        (unsigned long long)c.report->writes.transferred,(unsigned long long)c.report->writes.successful,c.report->cleanup_verified ? "verified" : "failed");
    if (fflush(stderr)!=0 || ferror(stderr)) { c.report->outcome=DP_VERIFY_OUTPUT; c.report->exit_code=result=DP_EXIT_IO; }
    if (options->output==DP_OUTPUT_TEXT) { if (!dp_verify_print(c.report,stdout)) { result=4; } }
    else {
        char *output=malloc(DP_VERIFY_EXPORT_CAPACITY); size_t length=0;
        if (output==NULL || _setmode(_fileno(stdout),_O_BINARY)==-1 || !dp_verify_serialize(c.report,options->output,output,DP_VERIFY_EXPORT_CAPACITY,&length) ||
            fwrite(output,1,length,stdout)!=length || fflush(stdout)!=0) { result=4; (void)fprintf(stderr,"Verification export failed.\n"); }
        free(output);
    }
    (void)SetConsoleCtrlHandler(verify_console,FALSE); free(c.report); return result;
}
