#include "health.h"
#include "test.h"
#include <string.h>

int main(void)
{
    dp_health_options options = {0}; char error[256];
    const wchar_t *valid[] = {L"diskpulse", L"--health", L"--drive", L"f:", L"--json"};
    const wchar_t *disk[] = {L"diskpulse", L"--disk", L"0", L"--health", L"--csv"};
    const wchar_t *all[] = {L"diskpulse", L"--health", L"--all-disks"};
    const wchar_t *bad[][6] = {
        {L"diskpulse",L"--health",L"--drive",L"F",L"--confirm-writes",NULL},
        {L"diskpulse",L"--health",L"--drive",L"F",L"--size",L"1M"},
        {L"diskpulse",L"--health",L"--drive",L"F",L"--write-only",NULL},
        {L"diskpulse",L"--health",L"--disk",L"65536",NULL,NULL},
        {L"diskpulse",L"--health",L"--disk",L"-1",NULL,NULL},
        {L"diskpulse",L"--health",L"--disk",L"18446744073709551616",NULL,NULL},
        {L"diskpulse",L"--health",L"--drive",L"\\\\.\\PhysicalDrive0",NULL,NULL},
        {L"diskpulse",L"--health",L"--drive",L"F",L"--all-disks",NULL},
        {L"diskpulse",L"--health",L"--all-disks",L"--json",L"--csv",NULL},
        {L"diskpulse",L"--health",L"--all-disks",L"--health",NULL,NULL},
        {L"diskpulse",L"--health",NULL,NULL,NULL,NULL}
    };
    CHECK(dp_health_requested(5, valid));
    CHECK(dp_health_parse_cli(5, valid, &options, error, sizeof(error)));
    CHECK(options.by_drive && options.drive == L'F' && options.output == DP_OUTPUT_JSON);
    CHECK(dp_health_parse_cli(5, disk, &options, error, sizeof(error)));
    CHECK(!options.by_drive && options.disk == 0 && options.output == DP_OUTPUT_CSV);
    CHECK(dp_health_parse_cli(3, all, &options, error, sizeof(error)) && options.all_disks);
    for (size_t index = 0; index < sizeof(bad) / sizeof(bad[0]); ++index) {
        int count = 0; while (count < 6 && bad[index][count] != NULL) { ++count; }
        CHECK(!dp_health_parse_cli(count, bad[index], &options, error, sizeof(error)) && error[0] != '\0');
    }
    CHECK(!dp_health_requested(65, all));
    CHECK(!dp_health_parse_cli(65, all, &options, error, sizeof(error)));
    return EXIT_SUCCESS;
}
