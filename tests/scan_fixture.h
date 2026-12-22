#ifndef DISKPULSE_SCAN_FIXTURE_H
#define DISKPULSE_SCAN_FIXTURE_H
#include "scan.h"
#include <string.h>

typedef struct scan_fake {
    uint64_t ticks, calls, slept, last_offset;
    bool cancel, leaked, exceeded;
    uint64_t capacity;
    unsigned int scenario;
    unsigned char *last_buffer;
    uint32_t last_length;
} scan_fake;

static bool fake_read(void *opaque, uint64_t offset, void *buffer, uint32_t length, uint32_t *bytes, uint32_t *error)
{
    scan_fake *fake = opaque;
    if (offset > fake->capacity || length > fake->capacity - offset) { fake->exceeded = true; }
    for (uint32_t index = 0; index < length; ++index) { if (((unsigned char *)buffer)[index] != 0) { fake->leaked = true; break; } }
    memset(buffer, 'X', length); if (length >= 13) { memcpy(buffer, "SECRET_SECTOR", 13); }
    fake->last_buffer = buffer; fake->last_length = length;
    ++fake->calls; fake->last_offset = offset; fake->ticks += fake->scenario == 8 ? 0 : (fake->calls == 1 ? 2 : 12);
    *bytes = length; *error = 0;
    if (fake->scenario == 1 || (fake->scenario == 2 && fake->calls == 1) || (fake->scenario == 3 && length > 512)) {
        *bytes = 0; *error = ERROR_CRC; return false;
    }
    if (fake->scenario == 4) { *bytes = length / 2; return true; }
    if (fake->scenario == 5) { *bytes = 0; *error = ERROR_ACCESS_DENIED; return false; }
    if (fake->scenario == 6) { *bytes = 0; *error = ERROR_DEVICE_NOT_CONNECTED; return false; }
    if (fake->scenario == 7) { fake->cancel = true; *bytes = 0; *error = ERROR_OPERATION_ABORTED; return false; }
    if (fake->scenario == 9) { *bytes = 0; *error = ERROR_NOT_SUPPORTED; return false; }
    if (fake->scenario == 10) { fake->cancel = true; return true; }
    if (fake->scenario == 11) { *bytes = length + 1; return true; }
    if (fake->scenario == 12) { fake->ticks = 99; return true; }
    return true;
}
static bool fake_clock(void *opaque, uint64_t *ticks) { *ticks = ((scan_fake *)opaque)->ticks; return true; }
static bool fake_cancelled(void *opaque) { return ((scan_fake *)opaque)->cancel; }
static void fake_sleep(void *opaque, uint32_t ms) { scan_fake *fake=opaque; fake->ticks += ms; fake->slept += ms; }
static void fake_utc(void *opaque, char *text, size_t size) { (void)opaque; (void)snprintf(text, size, "2026-12-01T00:00:00.000Z"); }
static void scan_fixture(dp_scan_options *options, dp_scan_target *target, dp_scan_backend *backend, scan_fake *fake)
{
    memset(options, 0, sizeof(*options)); memset(target, 0, sizeof(*target)); memset(backend, 0, sizeof(*backend)); memset(fake, 0, sizeof(*fake));
    options->confirmed = true; options->no_health = true; options->disk = 1; options->block_size = 4096; options->length = 8192;
    options->slow_ms = 10; options->max_extra_requests = 16; options->threshold_count = 4;
    options->max_consecutive_errors=DP_SCAN_DEFAULT_ERROR_LIMIT; options->temperature_interval=10;
    options->thresholds[0]=1; options->thresholds[1]=10; options->thresholds[2]=100; options->thresholds[3]=1000;
    target->verified = true; target->capacity = fake->capacity = 8192; target->disk=1; target->logical_sector=512; target->physical_sector=4096;
    target->open_attempted=target->disk_resolved=target->number_verified=true; target->identity_state=DP_SCAN_ID_VERIFIED;
    backend->cleanup.opened=1;
    (void)swprintf(target->path, 128, L"\\\\.\\PhysicalDrive1");
    backend->context=fake; backend->read=fake_read; backend->clock=fake_clock; backend->cancelled=fake_cancelled;
    backend->sleep=fake_sleep; backend->utc=fake_utc; backend->frequency=1000;
}
#endif
