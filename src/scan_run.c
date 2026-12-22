#include "scan.h"
#include "utils.h"
#include <fcntl.h>
#include <inttypes.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>

static dp_cancel scan_cancel;
typedef struct scan_run_context { const dp_scan_options *options; dp_scan_report *report; volatile LONG io_finished; int exit_code; } scan_run_context;

static BOOL WINAPI scan_console(DWORD event)
{
    if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT) { dp_cancel_request(&scan_cancel); return TRUE; }
    return FALSE;
}

static bool print_progress(void *context, const dp_scan_report *report, double current, double eta)
{
    FILE *stream = context;
    uint64_t processed = report->good_bytes + report->unreadable_bytes + report->unverified_bytes;
    double average = report->elapsed_seconds > 0 ? (double)report->good_bytes / report->elapsed_seconds : 0;
    (void)fprintf(stream, "Progress: %.2f%% processed; offset %" PRIu64 "; verified %" PRIu64
        " bytes; current %.3f MB/s; average %.3f MB/s; ETA ",
        100.0 * (double)processed / (double)report->options.length, report->current_offset, report->good_bytes,
        current / 1000000.0, average / 1000000.0);
    if (eta >= 0) { (void)fprintf(stream, "%.1f s", eta); } else { (void)fprintf(stream, "unavailable"); }
    (void)fprintf(stream, "; read errors %" PRIu64 "; slow requests %" PRIu64 "; initial-error streak %u/%u", report->read_errors, report->slow_requests,
        report->consecutive_initial_errors,report->options.max_consecutive_errors);
    if (report->options.temperature_limit && dp_health_temperature_valid(&report->temperature)) {
        (void)fprintf(stream,"; temperature %.2f C (limit %u C)",(double)report->temperature.kelvin-273.15,report->options.temperature_limit);
    } else if (report->options.temperature_limit) { (void)fprintf(stream,"; temperature unavailable"); }
    (void)fputc('\n',stream);
    return fflush(stream) == 0 && ferror(stream) == 0;
}

static void health_sample(uint32_t disk, dp_scan_health_sample *sample)
{
    static const char *fields[] = {"critical_warning", "composite_temperature", "media_integrity_errors",
        "error_log_entries", "available_spare", "percentage_used", "data_units_read", "data_units_written"};
    dp_health_options options = {0};
    dp_health_report *health;
    memset(sample, 0, sizeof(*sample)); sample->state = DP_HEALTH_UNAVAILABLE; sample->attempted = true;
    for (size_t index = 0; index < DP_SCAN_HEALTH_FIELDS; ++index) {
        (void)snprintf(sample->fields[index].name, sizeof(sample->fields[index].name), "%s", fields[index]);
        sample->fields[index].state = DP_HEALTH_UNAVAILABLE;
    }
    health = calloc(1, sizeof(*health));
    if (health == NULL) { sample->error = ERROR_NOT_ENOUGH_MEMORY; return; }
    options.disk = disk; dp_health_collect(&options, health);
    if (health->device_count == 1 && health->devices[0].number_verified && health->devices[0].metadata.number == disk) {
        const dp_health_device *device = &health->devices[0];
        sample->state = device->smart_query.state; sample->error = device->smart_query.windows_error;
        sample->property = device->smart_query.property; sample->valid = sample->state == DP_HEALTH_AVAILABLE;
        if (device->cleanup_error != 0) { sample->valid=false; sample->state=DP_HEALTH_UNAVAILABLE; sample->error=device->cleanup_error; }
        (void)snprintf(sample->model, sizeof(sample->model), "%s", device->metadata.model);
        (void)snprintf(sample->firmware, sizeof(sample->firmware), "%s", device->metadata.firmware);
        for (size_t index = 0; index < DP_SCAN_HEALTH_FIELDS; ++index) {
            for (size_t field = 0; field < device->field_count; ++field) {
                if (strcmp(fields[index], device->fields[field].name) == 0) { sample->fields[index] = device->fields[field]; break; }
            }
        }
    } else { sample->error = health->selection_error != 0 ? health->selection_error : ERROR_NOT_READY; }
    free(health);
}

static DWORD WINAPI scan_worker(void *argument)
{
    scan_run_context *context = argument;
    const dp_scan_options *options = context->options;
    dp_scan_report *report = context->report;
    dp_scan_target target;
    dp_scan_backend backend;
    dp_scan_health_sample before = {0};
    uint64_t length = 0;
    uint32_t error = 0;
    char message[256] = {0};
    bool opened = dp_scan_device_open(options, &scan_cancel, &target, &backend, &error, message, sizeof(message));
    report->options = *options; report->target = target; report->status = DP_SCAN_FAILED; report->exit_code = DP_EXIT_IO;
    if (!opened) {
        report->error = error; (void)snprintf(report->message, sizeof(report->message), "%s", message);
        if (dp_scan_classify(error, false) == DP_SCAN_UNSUPPORTED_ERROR) { report->status = DP_SCAN_UNSUPPORTED; report->exit_code = DP_EXIT_UNAVAILABLE; }
        if (dp_cancelled(&scan_cancel) && error == ERROR_OPERATION_ABORTED) { report->status = DP_SCAN_CANCELLED; report->exit_code = DP_EXIT_CANCELLED; }
        (void)fprintf(stderr, "DiskPulse scan: %s\n", message);
        if (error == ERROR_ACCESS_DENIED) { (void)fprintf(stderr, "Raw GENERIC_READ access was denied. No privilege elevation or alternate target was attempted.\n"); }
    } else {
        bool ready = dp_scan_range(options, &target, &length);
        if (!options->no_health && !dp_cancelled(&scan_cancel)) { health_sample(target.disk, &before); }
        ready = ready && dp_scan_device_verify(options, &target, &backend);
        if (ready) {
            ready = dp_fprint_path(stderr, "READ-ONLY scan target: ", target.path);
            (void)fprintf(stderr, "Scope: %s; disk %u; capacity %" PRIu64 " bytes; sectors logical/physical %u/%u\n"
                "Range: [%" PRIu64 ", %" PRIu64 ") bytes; length %" PRIu64 "; block %u; QD1; no locks/dismounts/repairs\n"
                "Model: %s; firmware: %s; rate limit %" PRIu64 " bytes/s (0=unlimited)\n",
                target.volume_scope ? "volume-relative (not full physical device)" : "physical-device-relative",
                target.disk, target.capacity, target.logical_sector, target.physical_sector,
                options->offset, options->offset + length, length, options->block_size,
                target.metadata.model[0] ? target.metadata.model : "unavailable", target.metadata.firmware[0] ? target.metadata.firmware : "unavailable",
                options->rate_limit);
            (void)fprintf(stderr,"Consecutive initial-error limit: %u; temperature monitoring: %s",options->max_consecutive_errors,options->temperature_limit ? "enabled" : "disabled");
            if (options->temperature_limit) { (void)fprintf(stderr," (%u C, every %u seconds after the prior poll)",options->temperature_limit,options->temperature_interval); }
            (void)fputc('\n',stderr);
            ready = ready && fflush(stderr) == 0 && ferror(stderr) == 0;
        }
        if (ready) {
            backend.progress = print_progress; backend.progress_context = stderr;
            dp_scan_execute(options, &target, &backend, report);
        } else {
            report->error = ERROR_INVALID_DATA; (void)snprintf(report->message, sizeof(report->message), "Target verification or pre-scan output failed; no reads issued.");
        }
        report->before = before;
        report->end_identity_verified = dp_scan_device_verify(options, &target, &backend);
        if (!report->end_identity_verified && report->status != DP_SCAN_CANCELLED) {
            report->status = DP_SCAN_FAILED; report->exit_code = DP_EXIT_IO; report->error = ERROR_MEDIA_CHANGED;
            (void)snprintf(report->message, sizeof(report->message), "Target identity/capacity could not be reverified after scanning.");
        }
        if (!options->no_health && report->end_identity_verified && !dp_cancelled(&scan_cancel)) { health_sample(target.disk, &report->after); }
        else { report->after.state = DP_HEALTH_UNAVAILABLE; report->after.error = options->no_health ? 0 : (dp_cancelled(&scan_cancel) ? ERROR_OPERATION_ABORTED : ERROR_NOT_READY); }
        (void)dp_scan_device_close(&backend);
    }
    report->target = target;
    report->cleanup = backend.cleanup;
    report->cleanup_verified = backend.cleanup.state == DP_SCAN_CLEANUP_NONE_OPENED || backend.cleanup.state == DP_SCAN_CLEANUP_CLOSED;
    if (backend.cleanup.state == DP_SCAN_CLEANUP_FAILED) {
        report->status = DP_SCAN_FAILED; report->exit_code = DP_EXIT_IO;
        if (report->error == 0) { report->error = backend.cleanup.windows_error; }
        (void)fprintf(stderr, "Raw scan handle cleanup failed (Windows error %u); setup error, if any, is preserved.\n", backend.cleanup.windows_error);
    }
    (void)InterlockedExchange(&context->io_finished, 1);
    context->exit_code = report->exit_code;
    if (options->output == DP_OUTPUT_TEXT) {
        if (!dp_scan_print(report, stdout)) { context->exit_code = DP_EXIT_IO; }
    } else {
        char *output = malloc(DP_SCAN_EXPORT_CAPACITY); size_t size = 0;
        if (output == NULL || _setmode(_fileno(stdout), _O_BINARY) == -1 ||
            !dp_scan_serialize(report, options->output, output, DP_SCAN_EXPORT_CAPACITY, &size) ||
            fwrite(output, 1, size, stdout) != size || fflush(stdout) != 0) { context->exit_code = DP_EXIT_IO; (void)fprintf(stderr, "Scan export failed.\n"); }
        free(output);
    }
    return 0;
}

int dp_scan_run(const dp_scan_options *options)
{
    scan_run_context context = {0}; HANDLE worker;
    if (!options->confirmed) {
        (void)fprintf(stderr, "Raw-device reads require --confirm-scan. Review the target and explicit --length or --full first. No raw handle was opened.\n");
        return DP_EXIT_CONFIRMATION;
    }
    context.options = options; context.report = calloc(1, sizeof(*context.report));
    if (context.report == NULL) { return DP_EXIT_IO; }
    scan_cancel.requested = 0;
    if (!SetConsoleCtrlHandler(NULL, FALSE) || !SetConsoleCtrlHandler(scan_console, TRUE)) { free(context.report); return DP_EXIT_IO; }
    worker = CreateThread(NULL, 0, scan_worker, &context, 0, NULL);
    if (worker == NULL) { (void)SetConsoleCtrlHandler(scan_console, FALSE); free(context.report); return DP_EXIT_IO; }
    for (;;) {
        DWORD wait = WaitForSingleObject(worker, 20);
        if (wait == WAIT_OBJECT_0) { break; }
        if (wait == WAIT_FAILED) { dp_cancel_request(&scan_cancel); }
        if (dp_cancelled(&scan_cancel) && InterlockedCompareExchange(&context.io_finished, 0, 0) == 0) { (void)CancelSynchronousIo(worker); }
    }
    if (!CloseHandle(worker)) {
        (void)fprintf(stderr, "Scan control-thread handle close failed (Windows error %lu).\n", (unsigned long)GetLastError());
        context.exit_code = DP_EXIT_IO;
    }
    (void)SetConsoleCtrlHandler(scan_console, FALSE); free(context.report);
    return context.exit_code;
}
