#include "scan.h"
#include "utils.h"
#include <string.h>

bool dp_scan_geometry_valid(const dp_scan_target *target)
{
    return target != NULL && target->verified && target->capacity != 0 && target->capacity <= INT64_MAX &&
        dp_is_power_of_two(target->logical_sector) && target->logical_sector >= 512 &&
        dp_is_power_of_two(target->physical_sector) && target->physical_sector >= target->logical_sector &&
        target->physical_sector <= DP_MIB && target->capacity % target->logical_sector == 0 &&
        target->sector_offset < target->physical_sector && target->sector_offset % target->logical_sector == 0;
}

bool dp_scan_range(const dp_scan_options *options, const dp_scan_target *target, uint64_t *length)
{
    uint64_t wanted;
    if (options == NULL || length == NULL || !dp_scan_geometry_valid(target) || options->offset > target->capacity ||
        options->block_size < target->logical_sector || options->block_size > 16 * DP_MIB ||
        !dp_is_power_of_two(options->block_size) || options->offset % target->logical_sector != 0 ||
        (options->full && options->offset != 0)) { return false; }
    wanted = options->full ? target->capacity : options->length;
    if (wanted == 0 || wanted > target->capacity - options->offset || wanted % target->logical_sector != 0) { return false; }
    *length = wanted; return true;
}

dp_scan_error_kind dp_scan_classify(uint32_t error, bool partial)
{
    if (partial) { return DP_SCAN_PARTIAL_READ; }
    switch (error) {
    case ERROR_CRC: case ERROR_READ_FAULT: case ERROR_SECTOR_NOT_FOUND: return DP_SCAN_READ_FAILURE;
    case ERROR_IO_DEVICE: case ERROR_SEM_TIMEOUT: case ERROR_TIMEOUT: return DP_SCAN_IO_UNVERIFIED;
    case ERROR_ACCESS_DENIED: case ERROR_SHARING_VIOLATION: return DP_SCAN_ACCESS_ERROR;
    case ERROR_INVALID_PARAMETER: case ERROR_BAD_LENGTH: case ERROR_INVALID_DATA: return DP_SCAN_PARAMETER_ERROR;
    case ERROR_DEVICE_NOT_CONNECTED: case ERROR_DEV_NOT_EXIST: case ERROR_NOT_READY:
    case ERROR_MEDIA_CHANGED: case ERROR_NO_MEDIA_IN_DRIVE: return DP_SCAN_REMOVED;
    case ERROR_INVALID_FUNCTION: case ERROR_NOT_SUPPORTED: return DP_SCAN_UNSUPPORTED_ERROR;
    case ERROR_OPERATION_ABORTED: return DP_SCAN_ABORTED;
    default: return DP_SCAN_OTHER_ERROR;
    }
}
const char *dp_scan_error_name(dp_scan_error_kind kind)
{
    static const char *names[] = {"logical_read_failure_not_physical_diagnosis", "io_path_or_device_unverified", "access_error",
        "parameter_or_response_error", "device_removed_or_not_ready", "unsupported_request", "operation_aborted", "partial_read", "other_error"};
    return (unsigned int)kind < sizeof(names) / sizeof(names[0]) ? names[kind] : "other_error";
}
const char *dp_scan_status_name(dp_scan_status status)
{
    switch (status) {
    case DP_SCAN_COMPLETED: return "completed";
    case DP_SCAN_CANCELLED: return "cancelled";
    case DP_SCAN_PARTIAL: return "partial";
    case DP_SCAN_UNSUPPORTED: return "unsupported";
    case DP_SCAN_THERMAL_STOP: return "thermal_stop";
    case DP_SCAN_MONITOR_FAILED: return "temperature_unavailable";
    case DP_SCAN_ERROR_LIMIT: return "consecutive_error_limit";
    default: return "failed";
    }
}

bool dp_scan_exceeds_ms(uint64_t ticks, uint64_t frequency, uint32_t milliseconds)
{
    uint64_t whole, fraction, threshold;
    if (frequency == 0 || !dp_u64_multiply(frequency / 1000, milliseconds, &whole)) { return false; }
    fraction = ((frequency % 1000) * milliseconds) / 1000;
    if (!dp_u64_add(whole, fraction, &threshold)) { return false; }
    return ticks > threshold; /* Exact strict threshold comparison, without ticks*1000 overflow. */
}

static size_t latency_bin(uint64_t ticks)
{
    unsigned int exponent = 0;
    uint64_t shifted = ticks;
    if (ticks == 0) { return 0; }
    while (shifted > 1) { shifted >>= 1; ++exponent; }
    return 1 + (size_t)exponent * 64 + (size_t)((ticks - (UINT64_C(1) << exponent)) >> (exponent > 6 ? exponent - 6 : 0));
}

bool dp_scan_latency_add(dp_scan_latency *latency, uint64_t ticks, uint64_t frequency, const dp_scan_options *options)
{
    static const uint32_t fixed[] = {1, 10, 100, 1000};
    double adjusted, sum;
    size_t bucket = 0;
    if (latency == NULL || options == NULL || frequency == 0 || options->threshold_count > DP_SCAN_MAX_THRESHOLDS || latency->count == UINT64_MAX) { return false; }
    if (latency->count == 0 || ticks < latency->minimum) { latency->minimum = ticks; }
    if (ticks > latency->maximum) { latency->maximum = ticks; }
    ++latency->count; ++latency->bins[latency_bin(ticks)];
    adjusted = (double)ticks - latency->correction; sum = latency->sum_ticks + adjusted;
    latency->correction = (sum - latency->sum_ticks) - adjusted; latency->sum_ticks = sum;
    while (bucket < options->threshold_count && dp_scan_exceeds_ms(ticks, frequency, options->thresholds[bucket])) { ++bucket; }
    ++latency->display[bucket];
    for (size_t index = 0; index < 4; ++index) { if (dp_scan_exceeds_ms(ticks, frequency, fixed[index])) { ++latency->over_ms[index]; } }
    return true;
}

bool dp_scan_percentile(const dp_scan_latency *latency, unsigned int permille, uint64_t *upper_ticks)
{
    uint64_t rank, cumulative = 0;
    if (latency == NULL || upper_ticks == NULL || latency->count == 0 || permille > 1000) { return false; }
    rank = (latency->count / 1000) * permille + ((latency->count % 1000) * permille + 999) / 1000;
    if (rank == 0) { rank = 1; }
    for (size_t index = 0; index < DP_SCAN_HIST_BINS; ++index) {
        if (!dp_u64_add(cumulative, latency->bins[index], &cumulative)) { return false; }
        if (cumulative >= rank) {
            uint64_t upper = 0;
            if (index != 0) {
                unsigned int exponent = (unsigned int)((index - 1) / 64);
                uint64_t width = UINT64_C(1) << (exponent > 6 ? exponent - 6 : 0);
                upper = (UINT64_C(1) << exponent) + ((index - 1) % 64) * width + (width - 1);
            }
            *upper_ticks = upper < latency->maximum ? upper : latency->maximum;
            return true;
        }
    }
    return false;
}

typedef struct scan_context {
    const dp_scan_backend *backend;
    dp_scan_report *report;
    unsigned char *buffer;
    uint64_t start, last_clock, progress_clock, progress_good, temperature_clock, rate_offset;
} scan_context;

static void progress(scan_context *context, bool final);

static void stop(scan_context *context, dp_scan_status status, uint32_t error, const char *message)
{
    context->report->status = status; context->report->error = error;
    (void)snprintf(context->report->message, sizeof(context->report->message), "%s", message);
}

static bool cancelled(scan_context *context)
{
    if (context->backend->cancelled(context->backend->context)) {
        stop(context, DP_SCAN_CANCELLED, ERROR_OPERATION_ABORTED, "Cancellation requested; the current synchronous request has returned.");
        return true;
    }
    return context->report->status != DP_SCAN_COMPLETED;
}

static bool clock_now(scan_context *context, uint64_t *now)
{
    if (!context->backend->clock(context->backend->context, now) || *now < context->last_clock) {
        stop(context, DP_SCAN_FAILED, ERROR_INVALID_DATA, "Invalid scan clock interval."); return false;
    }
    context->last_clock = *now;
    context->report->elapsed_seconds = (double)(*now - context->start) / (double)context->backend->frequency;
    return true;
}

static bool temperature_check(scan_context *context)
{
    dp_scan_report *report=context->report;
    if (report->options.temperature_limit==0) { return true; }
    if (cancelled(context)) { return false; }
    if (report->temperature_polls!=0 && (context->last_clock-context->temperature_clock)/report->frequency < report->options.temperature_interval) { return true; }
    if (report->temperature_polls==UINT64_MAX) { stop(context,DP_SCAN_FAILED,ERROR_ARITHMETIC_OVERFLOW,"Temperature poll accounting overflow."); return false; }
    memset(&report->temperature,0,sizeof(report->temperature)); report->temperature.state=DP_HEALTH_UNAVAILABLE;
    ++report->temperature_polls;
    bool ok=context->backend->temperature!=NULL && context->backend->temperature(context->backend->context,&report->temperature);
    uint64_t ended;
    if (!clock_now(context,&ended)) { return false; }
    context->temperature_clock=ended; report->temperature_last_elapsed=report->elapsed_seconds;
    if (cancelled(context)) { return false; }
    if (!ok || !dp_health_temperature_valid(&report->temperature)) {
        if (report->temperature.state==DP_HEALTH_AVAILABLE) { report->temperature.state=DP_HEALTH_INVALID; }
        stop(context,DP_SCAN_MONITOR_FAILED,report->temperature.windows_error ? report->temperature.windows_error : ERROR_NOT_READY,
            "Enabled temperature monitoring unavailable or target unverified; no further reads issued."); return false;
    }
    ++report->temperature_valid_samples;
    if (report->temperature.kelvin>report->maximum_temperature_kelvin) { report->maximum_temperature_kelvin=report->temperature.kelvin; }
    /* Compare centi-degrees exactly: integral Kelvin minus 273.15 Celsius. */
    if ((uint32_t)report->temperature.kelvin*100 >= report->options.temperature_limit*100+27315) {
        stop(context,DP_SCAN_THERMAL_STOP,0,"Configured temperature limit reached; no further reads issued."); return false;
    }
    return true;
}

/* ceil(a*b/d), with a<d. The result is <=b. The slow path performs long
 * multiplication/division without a 128-bit compiler extension or overflow. */
static uint64_t fraction_ticks(uint64_t a, uint64_t b, uint64_t d)
{
    uint64_t product, quotient=0, remainder=0;
    if (dp_u64_multiply(a,b,&product)) { return product/d+(product%d!=0 ? 1U : 0U); }
    for (unsigned int bit=64; bit!=0; --bit) {
        quotient*=2;
        if (remainder>=d-remainder) { remainder-=d-remainder; ++quotient; } else { remainder*=2; }
        if (((b>>(bit-1))&1)!=0) {
            if (remainder>=d-a) { remainder-=d-a; ++quotient; } else { remainder+=a; }
        }
    }
    return quotient+(remainder!=0 ? 1U : 0U);
}

static bool pace(scan_context *context, uint32_t next_length)
{
    dp_scan_report *report = context->report;
    uint64_t needed=0;
    if (report->options.rate_limit!=0) {
        uint64_t whole;
        if (!dp_u64_multiply(next_length/report->options.rate_limit,report->frequency,&whole) ||
            !dp_u64_add(whole,fraction_ticks(next_length%report->options.rate_limit,report->frequency,report->options.rate_limit),&needed) ||
            !dp_u64_add(context->rate_offset,needed,&needed)) {
            stop(context,DP_SCAN_FAILED,ERROR_ARITHMETIC_OVERFLOW,"Rate-limit deadline is not representable."); return false;
        }
    }
    while (!cancelled(context)) {
        uint64_t now; double wait_seconds;
        if (!clock_now(context, &now)) { return false; }
        if (!temperature_check(context)) { return false; }
        now=context->last_clock;
        progress(context, false);
        if (context->report->status != DP_SCAN_COMPLETED) { return false; }
        if (now-context->start>=needed) { return true; }
        wait_seconds = (double)(needed-(now-context->start))/(double)report->frequency;
        uint32_t wait_ms=50;
        if (wait_seconds<0.05) {
            double milliseconds=wait_seconds*1000;
            wait_ms=(uint32_t)milliseconds;
            if ((double)wait_ms<milliseconds || wait_ms==0) { ++wait_ms; }
        }
        context->backend->sleep(context->backend->context,wait_ms);
    }
    return false;
}

static void record_event(dp_scan_event *events, size_t *count, uint64_t *dropped, const dp_scan_event *event)
{
    if (*count < DP_SCAN_MAX_EVENTS) { events[(*count)++] = *event; } else { ++*dropped; }
}

static void slow_observation(dp_scan_report *report, uint64_t offset, uint64_t length)
{
    uint64_t end = offset + length;
    for (size_t index = 0; index < report->map_count; ++index) {
        if (offset < report->map[index].offset + report->map[index].length && end > report->map[index].offset) { ++report->map[index].slow_observations; }
    }
}

static void mark(scan_context *context, uint64_t offset, uint64_t length, dp_scan_region_state state, uint32_t error)
{
    dp_scan_report *report = context->report;
    uint64_t remaining = length, position = offset;
    while (remaining != 0) {
        size_t index = (size_t)((position - report->options.offset) / report->map_stride);
        if (index >= report->map_count) { stop(context, DP_SCAN_FAILED, ERROR_INVALID_DATA, "Region map bounds violated."); return; }
        dp_scan_region *region = &report->map[index];
        uint64_t amount = region->offset + region->length - position;
        if (amount > remaining) { amount = remaining; }
        if (region->good + region->unreadable + region->unverified > region->length - amount) {
            stop(context, DP_SCAN_FAILED, ERROR_INVALID_DATA, "Overlapping scan coverage detected."); return;
        }
        if (state == DP_SCAN_GOOD || state == DP_SCAN_SLOW) { region->good += amount; if (state == DP_SCAN_SLOW) { region->slow += amount; } }
        else if (state == DP_SCAN_UNREADABLE) { region->unreadable += amount; }
        else { region->unverified += amount; }
        position += amount; remaining -= amount;
    }
    if (state == DP_SCAN_GOOD || state == DP_SCAN_SLOW) { report->good_bytes += length; }
    else {
        dp_scan_event event = {0};
        event.offset = offset; event.length = length; event.error = error; event.elapsed_seconds = report->elapsed_seconds;
        event.region_state = state;
        event.kind = state == DP_SCAN_UNREADABLE ? DP_SCAN_READ_FAILURE : dp_scan_classify(error, error == 0);
        if (state == DP_SCAN_UNREADABLE) { report->unreadable_bytes += length; } else { report->unverified_bytes += length; }
        record_event(report->failed_ranges, &report->failed_range_count, &report->dropped_ranges, &event);
    }
    report->current_offset = offset + length;
}

static void progress(scan_context *context, bool final)
{
    dp_scan_report *report = context->report;
    double interval = (double)(context->last_clock - context->progress_clock) / (double)report->frequency;
    if (context->backend->progress != NULL && (final || interval >= 1.0)) {
        uint64_t processed = report->good_bytes + report->unreadable_bytes + report->unverified_bytes;
        double current = interval > 0 ? (double)(report->good_bytes - context->progress_good) / interval : 0;
        double eta = processed != 0 && report->elapsed_seconds > 0 ? (double)(report->options.length - processed) / ((double)processed / report->elapsed_seconds) : -1;
        if (!context->backend->progress(context->backend->progress_context, report, current, eta)) {
            stop(context, DP_SCAN_FAILED, ERROR_WRITE_FAULT, "Progress output failed; no further reads issued.");
        }
        context->progress_clock = context->last_clock; context->progress_good = report->good_bytes;
    }
}

static void region_read(scan_context *context, uint64_t offset, uint32_t length, bool child, uint32_t parent_error)
{
    dp_scan_report *report = context->report;
    uint32_t last_error = parent_error;
    dp_scan_error_kind kind = dp_scan_classify(last_error, last_error == 0);
    bool attempted = false;
    for (uint32_t attempt = 0;; ++attempt) {
        uint32_t bytes = 0, error = 0;
        uint64_t started, ended;
        bool ok, slow;
        dp_scan_event event = {0};
        if (cancelled(context)) {
            if (child || attempted) { mark(context, offset, length, DP_SCAN_UNVERIFIED, last_error); }
            return;
        }
        if ((child || attempt != 0) && report->extra_requests == report->options.max_extra_requests) { break; }
        if (!pace(context,length)) {
            if (child || attempted) { mark(context, offset, length, DP_SCAN_UNVERIFIED, last_error); }
            return;
        }
        if (!clock_now(context, &started)) { if (child || attempted) { mark(context, offset, length, DP_SCAN_UNVERIFIED, last_error); } return; }
        if (child || attempt != 0) {
            ++report->extra_requests;
            if (attempt != 0) { ++report->retries; } else { ++report->subdivision_requests; }
        }
        attempted = true;
        if (!dp_u64_add(report->attempted_bytes, length, &report->attempted_bytes) || report->requests == UINT64_MAX) {
            stop(context, DP_SCAN_FAILED, ERROR_ARITHMETIC_OVERFLOW, "Request accounting overflow."); return;
        }
        ++report->requests;
        /* Charge from the actual previous admission, not an old schedule.
         * Slow reads/polls cannot accumulate a multi-request catch-up burst. */
        context->rate_offset=started-context->start;
        ok = context->backend->read(context->backend->context, offset, context->buffer, length, &bytes, &error);
        bool timed = clock_now(context, &ended);
        /* The synchronous call returned; raw contents are never inspected,
         * retained in reports, or exported. Clear before progress/another read. */
        SecureZeroMemory(context->buffer, report->options.block_size);
        if (bytes > length) {
            mark(context, offset, length, DP_SCAN_UNVERIFIED, ERROR_INVALID_DATA);
            stop(context, DP_SCAN_FAILED, ERROR_INVALID_DATA, "Invalid read byte count."); return;
        }
        report->transferred_bytes += bytes;
        if (!timed) {
            mark(context, offset, length, DP_SCAN_UNVERIFIED, ERROR_INVALID_DATA);
            stop(context, DP_SCAN_FAILED, ERROR_INVALID_DATA, "Read response could not be timed; region remains unverified."); return;
        }
        event.offset = offset; event.length = length; event.transferred = bytes; event.latency_ticks = ended - started;
        event.elapsed_seconds = report->elapsed_seconds;
        if (!dp_scan_latency_add(&report->latency, event.latency_ticks, report->frequency, &report->options)) {
            mark(context, offset, length, DP_SCAN_UNVERIFIED, ERROR_ARITHMETIC_OVERFLOW);
            stop(context, DP_SCAN_FAILED, ERROR_ARITHMETIC_OVERFLOW, "Latency accounting failed."); return;
        }
        slow = dp_scan_exceeds_ms(event.latency_ticks, report->frequency, report->options.slow_ms);
        if (ok && bytes == length) {
            if (!child && attempt==0) { report->consecutive_initial_errors=0; }
            if (slow) {
                ++report->slow_requests; slow_observation(report, offset, length);
                record_event(report->slow, &report->slow_count, &report->dropped_slow, &event);
            }
            mark(context, offset, length, slow ? DP_SCAN_SLOW : DP_SCAN_GOOD, 0); progress(context, false); return;
        }
        ++report->read_errors;
        kind = dp_scan_classify(error, ok && bytes != length);
        last_error = error; event.error = error; event.kind = kind;
        record_event(report->errors, &report->error_count, &report->dropped_errors, &event);
        if (!child && attempt==0) {
            ++report->initial_read_errors; ++report->consecutive_initial_errors;
            if (report->consecutive_initial_errors>report->peak_consecutive_initial_errors) { report->peak_consecutive_initial_errors=report->consecutive_initial_errors; }
        }
        if (slow) {
            ++report->slow_requests; slow_observation(report, offset, length);
            record_event(report->slow, &report->slow_count, &report->dropped_slow, &event);
        }
        if (cancelled(context)) { mark(context, offset, length, DP_SCAN_UNVERIFIED, error); return; }
        if (kind != DP_SCAN_READ_FAILURE && kind != DP_SCAN_IO_UNVERIFIED && kind != DP_SCAN_PARTIAL_READ) {
            mark(context, offset, length, DP_SCAN_UNVERIFIED, error);
            stop(context, kind == DP_SCAN_UNSUPPORTED_ERROR ? DP_SCAN_UNSUPPORTED : DP_SCAN_FAILED, error, dp_scan_error_name(kind)); return;
        }
        /* Only the first request for each top-level block affects this count.
         * Recovery does not erase evidence of a run of failing initial reads. */
        if (report->consecutive_initial_errors>=report->options.max_consecutive_errors) {
            mark(context,offset,length,kind==DP_SCAN_READ_FAILURE ? DP_SCAN_UNREADABLE : DP_SCAN_UNVERIFIED,error);
            stop(context,DP_SCAN_ERROR_LIMIT,error,"Consecutive initial-read error limit reached; remaining range is unscanned."); return;
        }
        if (attempt >= report->options.retries || report->extra_requests >= report->options.max_extra_requests) { break; }
    }
    if (report->options.subdivide && length >= 2 * report->target.logical_sector &&
        report->options.max_extra_requests - report->extra_requests >= 2 && !cancelled(context)) {
        uint32_t left = (length / report->target.logical_sector / 2) * report->target.logical_sector;
        ++report->subdivisions;
        region_read(context, offset, left, true, last_error);
        region_read(context, offset + left, length - left, true, last_error);
    } else {
        mark(context, offset, length, attempted && kind == DP_SCAN_READ_FAILURE ? DP_SCAN_UNREADABLE : DP_SCAN_UNVERIFIED, last_error);
    }
    progress(context, false);
}

void dp_scan_execute(const dp_scan_options *options, const dp_scan_target *target, const dp_scan_backend *backend, dp_scan_report *report)
{
    scan_context context = {0};
    uint64_t length, allocation_size, aligned, sectors, bin_sectors;
    void *allocation = NULL;
    memset(report, 0, sizeof(*report)); report->options = *options; report->target = *target;
    report->status = DP_SCAN_FAILED; report->exit_code = DP_EXIT_IO;
    if (backend == NULL || backend->read == NULL || backend->clock == NULL || backend->cancelled == NULL || backend->sleep == NULL ||
        backend->frequency == 0 || !options->confirmed || !dp_scan_range(options, target, &length) ||
        options->retries > 2 || options->max_extra_requests > 4096 || options->threshold_count == 0 ||
        options->max_consecutive_errors==0 || options->max_consecutive_errors>DP_SCAN_MAX_ERROR_LIMIT ||
        (options->temperature_limit!=0 && (options->temperature_limit<30 || options->temperature_limit>85 || options->temperature_interval<1 || options->temperature_interval>300)) ||
        options->threshold_count > DP_SCAN_MAX_THRESHOLDS || options->slow_ms == 0 || options->slow_ms > 60000) {
        report->error = ERROR_INVALID_PARAMETER; return;
    }
    for (size_t index = 0; index < options->threshold_count; ++index) {
        if (options->thresholds[index] == 0 || options->thresholds[index] > 60000 ||
            (index != 0 && options->thresholds[index] <= options->thresholds[index - 1])) { report->error = ERROR_INVALID_PARAMETER; return; }
    }
    report->options.length = length; report->frequency = backend->frequency; report->current_offset = options->offset;
    sectors = length / target->logical_sector;
    bin_sectors = sectors / DP_SCAN_MAP_REGIONS + (sectors % DP_SCAN_MAP_REGIONS != 0 ? 1 : 0);
    report->map_stride = bin_sectors * target->logical_sector;
    for (uint64_t relative = 0; relative < length; ) {
        dp_scan_region *region = &report->map[report->map_count++];
        region->offset = options->offset + relative; region->length = length - relative;
        if (region->length > report->map_stride) { region->length = report->map_stride; }
        relative += region->length;
    }
    if (!dp_u64_add(options->block_size, target->physical_sector - 1, &allocation_size)) { report->error = ERROR_ARITHMETIC_OVERFLOW; return; }
    allocation = VirtualAlloc(NULL, (SIZE_T)allocation_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (allocation == NULL || !dp_align_up((uint64_t)(uintptr_t)allocation, target->physical_sector, &aligned)) {
        if (allocation != NULL) { (void)VirtualFree(allocation, 0, MEM_RELEASE); }
        report->error = ERROR_NOT_ENOUGH_MEMORY; return;
    }
    context.backend = backend; context.report = report; context.buffer = (unsigned char *)(uintptr_t)aligned;
    SecureZeroMemory(context.buffer, options->block_size);
    if (!backend->clock(backend->context, &context.start)) { report->error = ERROR_INVALID_DATA; goto cleanup; }
    context.last_clock = context.progress_clock = context.start;
    if (backend->utc != NULL) { backend->utc(backend->context, report->started_utc, sizeof(report->started_utc)); }
    report->status = DP_SCAN_COMPLETED;
    for (uint64_t relative = 0; relative < length && !cancelled(&context); ) {
        uint32_t amount = length - relative < options->block_size ? (uint32_t)(length - relative) : options->block_size;
        region_read(&context, options->offset + relative, amount, false, 0);
        relative += amount;
    }
    { uint64_t end; (void)clock_now(&context, &end); }
    if (report->status==DP_SCAN_COMPLETED) { (void)temperature_check(&context); }
    if (report->status == DP_SCAN_COMPLETED && report->good_bytes != length) { report->status = DP_SCAN_PARTIAL; }
    progress(&context, true);
cleanup:
    SecureZeroMemory(context.buffer, options->block_size);
    if (!VirtualFree(allocation, 0, MEM_RELEASE)) { report->status = DP_SCAN_FAILED; report->error = GetLastError(); }
    switch (report->status) {
    case DP_SCAN_COMPLETED: report->exit_code = DP_EXIT_OK; break;
    case DP_SCAN_CANCELLED: report->exit_code = DP_EXIT_CANCELLED; break;
    case DP_SCAN_PARTIAL: report->exit_code = DP_EXIT_INCOMPLETE; break;
    case DP_SCAN_THERMAL_STOP: case DP_SCAN_ERROR_LIMIT: report->exit_code=DP_EXIT_INCOMPLETE; break;
    case DP_SCAN_UNSUPPORTED: report->exit_code = DP_EXIT_UNAVAILABLE; break;
    default: report->exit_code = DP_EXIT_IO; break;
    }
}
