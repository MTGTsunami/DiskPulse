#include "report.h"
#include "test.h"
#include <inttypes.h>
#include <string.h>

static uint64_t written;

static int check_suite(dp_config *config, unsigned int scenario)
{
    dp_suite_report *report = calloc(1, sizeof(*report));
    dp_cancel cancel = {0};
    int status;
    CHECK(report != NULL);
    status = dp_suite_execute(config, &cancel, report, NULL);
    written += report->writes.completed;
    if (status != DP_EXIT_OK) { (void)fprintf(stderr, "Suite failed: %s\n", report->error); }
    CHECK(status == DP_EXIT_OK && report->cleanup_verified && report->target_verified);
    CHECK(report->writes.preparation == DP_MIB && report->writes.completed <= config->write_budget);
    CHECK(report->writes.reserved <= config->write_budget);
    CHECK(report->device.volume_id[0] != L'\0' && report->device.alignment_available);
    if (scenario == 0) {
        CHECK(report->result_count == 16 && report->aggregate_count == 8);
        CHECK(report->results[0].status == DP_RUN_COMPLETE && report->results[1].status == DP_RUN_LIMITED_BUDGET);
        CHECK(report->results[1].measurement.metrics.completed_operations == 3);
        CHECK(report->results[1].written_bytes == 12288);
        CHECK(report->writes.completed == DP_MIB + 12288 && !report->complete);
        for (size_t index = 0; index < report->result_count; ++index) {
            const dp_run_result *row = &report->results[index];
            if (!row->write) {
                CHECK(row->status == DP_RUN_COMPLETE && row->measurement.drained);
                CHECK(row->measurement.submitted == row->measurement.completion_packets);
            } else if (index != 1) { CHECK(row->status == DP_RUN_SKIPPED_BUDGET && !row->measurement_attempted); }
        }
        for (size_t index = 0; index < report->aggregate_count; ++index) {
            CHECK(report->aggregates[index].included == (report->aggregates[index].write ? 0U : 2U));
        }
    } else if (scenario == 1) {
        CHECK(report->result_count == 4 && report->complete && report->writes.completed == DP_MIB);
        CHECK(config->synchronous && report->results[0].block_size == DP_MIB && report->results[0].queue_depth == 1);
        CHECK(report->results[1].queue_depth == 1 && report->results[2].queue_depth == 1);
        CHECK(report->results[3].block_size == 4096 && report->results[3].queue_depth == 1);
    } else {
        CHECK(report->writes.completed == DP_MIB + 8192 && report->writes.warmup == 8192);
        CHECK(report->writes.measurement == 0 && report->results[0].warmup_attempted);
        CHECK(report->results[0].warmup.drained && report->results[0].warmup.stop == DP_STOP_BUDGET);
        for (size_t index = 0; index < report->result_count; ++index) {
            CHECK(report->results[index].status == DP_RUN_SKIPPED_BUDGET && !report->results[index].measurement_attempted);
        }
    }
    free(report);
    return EXIT_SUCCESS;
}

int main(void)
{
    dp_config config;
    wchar_t directory[260];
    DWORD length = GetCurrentDirectoryW(260, directory);
    int result;
    CHECK(length >= 3 && length < 260);
    dp_config_defaults(&config);
    config.drive = directory[0];
    (void)swprintf(config.directory, 260, L"%ls", directory);
    config.file_size = DP_MIB;
    config.block_size = 4096; config.block_override = true;
    config.queue_depth = 2; config.queue_override = true;
    config.all_profiles = true; config.repetitions = 2;
    config.write_budget = DP_MIB + 12288; config.confirm_writes = true;
    result = check_suite(&config, 0);
    if (result == EXIT_SUCCESS) {
        config.block_size = DP_MIB; config.block_override = false;
        config.queue_depth = 1; config.queue_override = true; config.synchronous = true;
        config.repetitions = 1; config.run_write = false; config.write_budget = DP_MIB;
        result = check_suite(&config, 1);
    }
    if (result == EXIT_SUCCESS) {
        config.block_size = 4096; config.block_override = true;
        config.synchronous = false;
        config.queue_depth = 2; config.queue_override = true;
        config.run_write = true; config.run_read = false; config.warmup_seconds = 1;
        config.write_budget = DP_MIB + 8192; config.repetitions = 2;
        result = check_suite(&config, 2);
    }
    (void)printf("SUITE_TEST_BYTES_WRITTEN=%" PRIu64 "\n", written);
    CHECK(result == EXIT_SUCCESS && written == UINT64_C(3166208));
    return EXIT_SUCCESS;
}
