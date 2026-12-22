#include "test.h"
#include "scan_fixture.h"
#include <math.h>

int main(void)
{
    dp_scan_options options; dp_scan_target target; dp_scan_backend backend; scan_fake fake;
    dp_scan_report *report = calloc(1, sizeof(*report));
    CHECK(report != NULL);
    scan_fixture(&options, &target, &backend, &fake);
    dp_scan_execute(&options, &target, &backend, report);
    CHECK(report->status == DP_SCAN_COMPLETED && report->good_bytes == 8192 && report->attempted_bytes == 8192);
    CHECK(!fake.leaked && !fake.exceeded && report->slow_requests == 1 && report->slow_count == 1);
    CHECK(report->slow[0].offset == 4096 && fabs(report->slow[0].elapsed_seconds - .014) < 1e-12);
    CHECK(report->latency.count == 2 && report->latency.minimum == 2 && report->latency.maximum == 12 && report->latency.sum_ticks == 14);
    CHECK(report->latency.over_ms[0] == 2 && report->latency.over_ms[1] == 1 && report->latency.over_ms[2] == 0);
    uint64_t percentile;
    CHECK(dp_scan_percentile(&report->latency, 500, &percentile) && percentile == 2);
    CHECK(dp_scan_percentile(&report->latency, 999, &percentile) && percentile == 12);
    for (unsigned int scenario = 1; scenario <= 12; ++scenario) {
        scan_fixture(&options, &target, &backend, &fake); fake.scenario = scenario;
        if (scenario == 2) { options.retries=1; }
        if (scenario == 3) { options.subdivide=true; options.length=4096; }
        if (scenario == 8) { options.rate_limit=DP_MIB; }
        if (scenario == 12) { fake.ticks=100; }
        dp_scan_execute(&options, &target, &backend, report);
        CHECK(!fake.leaked && !fake.exceeded);
        CHECK(report->good_bytes + report->unreadable_bytes + report->unverified_bytes <= options.length);
        CHECK(report->extra_requests == report->retries + report->subdivision_requests && report->extra_requests <= options.max_extra_requests);
        if (scenario == 1) { CHECK(report->status==DP_SCAN_PARTIAL && report->unreadable_bytes==8192 && report->good_bytes==0); }
        if (scenario == 2) { CHECK(report->status==DP_SCAN_COMPLETED && report->retries==1 && report->attempted_bytes==12288 && report->good_bytes==8192); }
        if (scenario == 3) { CHECK(report->status==DP_SCAN_COMPLETED && report->subdivisions==7 && report->extra_requests==14 && report->good_bytes==4096); }
        if (scenario == 4) { CHECK(report->status==DP_SCAN_PARTIAL && report->unverified_bytes==8192 && report->transferred_bytes==4096 && report->good_bytes==0); }
        if (scenario == 5 || scenario == 6) { CHECK(report->status==DP_SCAN_FAILED && fake.calls==1 && report->unverified_bytes==4096); }
        if (scenario == 7) { CHECK(report->status==DP_SCAN_CANCELLED && fake.calls==1 && report->unverified_bytes==4096); }
        if (scenario == 8) { CHECK(report->status==DP_SCAN_COMPLETED && fake.slept>=4); }
        if (scenario == 9) { CHECK(report->status==DP_SCAN_UNSUPPORTED && fake.calls==1); }
        if (scenario == 10) { CHECK(report->status==DP_SCAN_CANCELLED && report->good_bytes==4096 && fake.calls==1); }
        if (scenario == 11) { CHECK(report->status==DP_SCAN_FAILED && report->good_bytes==0 && report->unverified_bytes==4096); }
        if (scenario == 12) { CHECK(report->status==DP_SCAN_FAILED && report->transferred_bytes==4096 && report->latency.count==0); }
    }
    scan_fixture(&options, &target, &backend, &fake); fake.scenario=1; options.retries=2; options.subdivide=true; options.max_extra_requests=3;
    dp_scan_execute(&options, &target, &backend, report);
    CHECK(report->extra_requests==3 && report->requests==5 && report->good_bytes==0);
    scan_fixture(&options, &target, &backend, &fake); fake.scenario=1; options.subdivide=true; options.max_extra_requests=2; options.length=4096;
    dp_scan_execute(&options, &target, &backend, report);
    CHECK(report->extra_requests==2 && report->unreadable_bytes==4096 && report->good_bytes==0);
    scan_fixture(&options, &target, &backend, &fake); fake.cancel=true;
    dp_scan_execute(&options, &target, &backend, report);
    CHECK(report->status==DP_SCAN_CANCELLED && fake.calls==0 && report->unverified_bytes==0);
    scan_fixture(&options, &target, &backend, &fake);
    target.capacity=fake.capacity=(uint64_t)INT64_MAX-511; options.offset=target.capacity-512; options.length=512;
    dp_scan_execute(&options, &target, &backend, report);
    CHECK(report->status==DP_SCAN_COMPLETED && report->good_bytes==512 && fake.last_offset==options.offset && !fake.exceeded);
    scan_fixture(&options, &target, &backend, &fake); fake.scenario=1; options.length=target.capacity=fake.capacity=512*300; options.block_size=512;
    options.max_consecutive_errors=DP_SCAN_MAX_ERROR_LIMIT; /* Explicitly exercise bounded event truncation, not the default breaker. */
    dp_scan_execute(&options, &target, &backend, report);
    CHECK(report->read_errors==300 && report->error_count==256 && report->dropped_errors==44 && report->map_count<=256);
    CHECK(report->failed_range_count==256 && report->dropped_ranges==44);
    memset(&report->latency, 0, sizeof(report->latency));
    for (size_t index=0; index<1500000; ++index) { CHECK(dp_scan_latency_add(&report->latency, 1001, 1000000, &options)); }
    CHECK(report->latency.count==1500000 && sizeof(report->latency)<34000);
    CHECK(dp_scan_percentile(&report->latency, 990, &percentile) && percentile==1001);
    CHECK(dp_scan_latency_add(&report->latency, UINT64_MAX, 1000000, &options));
    CHECK(dp_scan_percentile(&report->latency, 1000, &percentile) && percentile==UINT64_MAX);
    CHECK(!dp_scan_exceeds_ms(10000, 10000000, 1) && dp_scan_exceeds_ms(10001, 10000000, 1));
    CHECK(!dp_scan_exceeds_ms(UINT64_MAX, UINT64_MAX, 60000));
    memset(&report->latency, 0, sizeof(report->latency));
    { const uint64_t values[] = {1000,1100,1200,1300};
      for (size_t index=0; index<4; ++index) { CHECK(dp_scan_latency_add(&report->latency,values[index],1000000,&options)); } }
    CHECK(report->latency.sum_ticks==4600 && report->latency.count==4);
    CHECK(dp_scan_percentile(&report->latency,500,&percentile) && percentile==1103);
    CHECK(dp_scan_percentile(&report->latency,950,&percentile) && percentile==1300);
    free(report);
    (void)puts("SCAN_ENGINE_STORAGE_WRITES=0; RAW_DEVICE_READS=0 (simulated reader)");
    return EXIT_SUCCESS;
}
