#include "scan.h"
#include "test.h"
#include <string.h>

int main(void)
{
    dp_scan_options options;
    dp_scan_target target = {.verified=true,.capacity=UINT64_C(1099511627776),.logical_sector=512,.physical_sector=4096};
    uint64_t length;
    char error[256];
    const wchar_t *args[] = {L"diskpulse",L"--scan",L"--disk",L"1",L"--length",L"64M",L"--confirm-scan",L"--rate-limit",L"500M"};
    CHECK(dp_scan_requested(9, args) && dp_scan_parse_cli(9, args, &options, error, sizeof(error)));
    CHECK(options.confirmed && !options.by_drive && options.disk == 1 && options.block_size == DP_MIB && options.length == 64 * DP_MIB);
    CHECK(options.rate_limit == 500 * DP_MIB && options.retries == 0 && !options.subdivide);
    CHECK(options.max_consecutive_errors==16 && options.temperature_limit==0 && options.temperature_interval==10);
    const wchar_t *thermal[]={L"x",L"--scan",L"--disk",L"1",L"--length",L"1M",L"--temperature-limit",L"65",L"--temperature-interval",L"10",L"--max-consecutive-errors",L"16",L"--no-health"};
    dp_scan_options protected_options;
    CHECK(dp_scan_parse_cli(13,thermal,&protected_options,error,sizeof(error)) && protected_options.temperature_limit==65 && protected_options.no_health);
    const wchar_t *bad_limit[]={L"0",L"29",L"86",L"-1",L"65.5",L"18446744073709551616"};
    for (size_t index=0; index<sizeof(bad_limit)/sizeof(bad_limit[0]); ++index) { thermal[7]=bad_limit[index]; CHECK(!dp_scan_parse_cli(13,thermal,&protected_options,error,sizeof(error))); }
    thermal[7]=L"65"; thermal[9]=L"0"; CHECK(!dp_scan_parse_cli(13,thermal,&protected_options,error,sizeof(error)));
    thermal[9]=L"301"; CHECK(!dp_scan_parse_cli(13,thermal,&protected_options,error,sizeof(error)));
    thermal[9]=L"10"; thermal[11]=L"0"; CHECK(!dp_scan_parse_cli(13,thermal,&protected_options,error,sizeof(error)));
    thermal[11]=L"1025"; CHECK(!dp_scan_parse_cli(13,thermal,&protected_options,error,sizeof(error)));
    const wchar_t *interval_only[]={L"x",L"--scan",L"--disk",L"1",L"--length",L"1M",L"--temperature-interval",L"10"};
    CHECK(!dp_scan_parse_cli(8,interval_only,&protected_options,error,sizeof(error)));
    CHECK(dp_scan_range(&options, &target, &length) && length == options.length);
    const wchar_t *full[] = {L"diskpulse",L"--scan",L"--drive",L"f:",L"--full",L"--histogram-ms",L"1,2,8,100",L"--retries",L"2",L"--subdivide"};
    CHECK(dp_scan_parse_cli(10, full, &options, error, sizeof(error)) && !options.confirmed && options.full && options.by_drive);
    CHECK(dp_scan_range(&options, &target, &length) && length == target.capacity);
    const wchar_t *bad[][8] = {
        {L"x",L"--scan",L"--disk",L"1"},
        {L"x",L"--scan",L"--disk",L"1",L"--full",L"--length",L"1M"},
        {L"x",L"--scan",L"--disk",L"1",L"--full",L"--offset",L"0"},
        {L"x",L"--scan",L"--disk",L"1",L"--length",L"0"},
        {L"x",L"--scan",L"--disk",L"-1",L"--length",L"1M"},
        {L"x",L"--scan",L"--disk",L"1",L"--length",L"9223372036854775808"},
        {L"x",L"--scan",L"--drive",L"\\\\.\\PhysicalDrive1",L"--length",L"1M"},
        {L"x",L"--scan",L"--drive",L"F",L"--full",L"--disk",L"1"},
        {L"x",L"--scan",L"--disk",L"1",L"--full",L"--histogram-ms",L"10,1"},
        {L"x",L"--scan",L"--disk",L"1",L"--full",L"--histogram-ms",L"1,,10"},
        {L"x",L"--scan",L"--disk",L"1",L"--full",L"--retries",L"3"},
        {L"x",L"--scan",L"--disk",L"1",L"--full",L"--max-extra-requests",L"4097"},
        {L"x",L"--scan",L"--disk",L"1",L"--full",L"--write-only"},
        {L"x",L"--scan",L"--disk",L"1",L"--full",L"--health"},
        {L"x",L"--scan",L"--disk",L"1",L"--full",L"--json",L"--csv"}
    };
    for (size_t index = 0; index < sizeof(bad)/sizeof(bad[0]); ++index) {
        int count=0; while (count < 8 && bad[index][count]) { ++count; }
        CHECK(!dp_scan_parse_cli(count, bad[index], &options, error, sizeof(error)));
    }
    CHECK(dp_scan_parse_cli(9, args, &options, error, sizeof(error)));
    target.capacity = (uint64_t)INT64_MAX - 511;
    options.offset = target.capacity - 512; options.length = 512;
    CHECK(dp_scan_range(&options, &target, &length));
    options.length = 1024; CHECK(!dp_scan_range(&options, &target, &length));
    options.offset = UINT64_MAX - 511; CHECK(!dp_scan_range(&options, &target, &length));
    options.offset = 1; options.length = 512; CHECK(!dp_scan_range(&options, &target, &length));
    target.logical_sector = 0; CHECK(!dp_scan_geometry_valid(&target));
    target.logical_sector = 512; target.physical_sector = 513; CHECK(!dp_scan_geometry_valid(&target));
    target.physical_sector = 4096; target.sector_offset = 4096; CHECK(!dp_scan_geometry_valid(&target));
    CHECK(dp_scan_classify(ERROR_ACCESS_DENIED, false) == DP_SCAN_ACCESS_ERROR);
    CHECK(dp_scan_classify(ERROR_DEVICE_NOT_CONNECTED, false) == DP_SCAN_REMOVED);
    CHECK(dp_scan_classify(ERROR_INVALID_PARAMETER, false) == DP_SCAN_PARAMETER_ERROR);
    CHECK(dp_scan_classify(ERROR_IO_DEVICE, false) == DP_SCAN_IO_UNVERIFIED);
    CHECK(dp_scan_classify(0, true) == DP_SCAN_PARTIAL_READ);
    CHECK(strcmp(dp_nvme_status_description(0, 2), "Invalid Field in Command") == 0);
    return EXIT_SUCCESS;
}
