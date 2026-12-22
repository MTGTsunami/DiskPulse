#include "benchmark.h"
#include "disk_info.h"
#include "test.h"

#include <string.h>

typedef struct invalid_value {
    const wchar_t *option;
    const wchar_t *value;
} invalid_value;

int main(void)
{
    dp_config config;
    dp_config original;
    dp_disk_info disk;
    char error[256];
    size_t index;
    size_t profile_count;
    const dp_profile *profiles = dp_profiles(&profile_count);
    const wchar_t *defaults[] = {L"diskpulse"};
    const invalid_value invalid[] = {
        {L"--drive", L""}, {L"--drive", L"C:\\users"}, {L"--drive", L"CC"},
        {L"--drive", L"\\\\.\\PhysicalDrive0"}, {L"--drive", L"\\\\.\\C:"},
        {L"--drive", L"\\\\server\\share"}, {L"--drive", L"1"},
        {L"--size", L"0"}, {L"--size", L"512K"}, {L"--size", L"1048577"},
        {L"--size", L"2T"}, {L"--size", L"1G"},
        {L"--size", L"18446744073709551616"}, {L"--size", L"18446744073709551615G"},
        {L"--block-size", L"0"}, {L"--block-size", L"256"}, {L"--block-size", L"3K"},
        {L"--block-size", L"32M"}, {L"--queue-depth", L"0"}, {L"--queue-depth", L"129"},
        {L"--queue-depth", L"4294967296"}, {L"--threads", L"0"}, {L"--threads", L"17"},
        {L"--duration", L"0"}, {L"--duration", L"61"}, {L"--duration", L"-1"},
        {L"--duration", L"1.5"}, {L"--duration", L"+1"}, {L"--duration", L" 1"},
        {L"--warmup", L"31"}, {L"--warmup", L"-1"}, {L"--profile", L"bogus"},
        {L"--write-budget", L"64M"}, {L"--write-budget", L"2T"}, {L"--write-budget", L"0"}
    };
    CHECK(profile_count == 4 && profiles[0].queue_depth == 8);
    CHECK(profiles[2].block_size == 4096 && profiles[2].queue_depth == 32);
    CHECK(dp_parse_cli(1, defaults, &config, error, sizeof(error)) == DP_CLI_RUN);
    CHECK(error[0] == '\0' && config.drive == L'C');
    CHECK(config.file_size == 64 * DP_MIB && config.write_budget == 256 * DP_MIB);
    CHECK(config.queue_depth == 1 && config.threads == 1 && config.warmup_seconds == 0);
    CHECK(config.run_read && config.run_write && !config.write_through);
    /* Snapshot bytes, including padding, to detect any write on parse failure. */
    memcpy(&original, &config, sizeof(original));
    for (index = 0; index < sizeof(invalid) / sizeof(invalid[0]); ++index) {
        const wchar_t *args[] = {L"diskpulse", invalid[index].option, invalid[index].value};
        CHECK(dp_parse_cli(3, args, &config, error, sizeof(error)) == DP_CLI_ERROR);
        CHECK(error[0] != '\0' && memcmp(&config, &original, sizeof(config)) == 0);
    }
    {
        const wchar_t *args[] = {L"diskpulse", L"--read-only", L"--write-only"};
        CHECK(dp_parse_cli(3, args, &config, error, sizeof(error)) == DP_CLI_ERROR);
    }
    {
        const wchar_t *args[] = {L"diskpulse", L"--csv", L"--json"};
        CHECK(dp_parse_cli(3, args, &config, error, sizeof(error)) == DP_CLI_ERROR);
    }
    {
        const wchar_t *args[] = {L"diskpulse", L"--duration", L"1", L"--duration", L"2"};
        CHECK(dp_parse_cli(5, args, &config, error, sizeof(error)) == DP_CLI_ERROR);
    }
    {
        const wchar_t *args[] = {L"diskpulse", L"--help", L"--read-only"};
        CHECK(dp_parse_cli(3, args, &config, error, sizeof(error)) == DP_CLI_ERROR);
    }
    {
        const wchar_t *args[] = {L"diskpulse", L"--help"};
        CHECK(dp_parse_cli(2, args, &config, error, sizeof(error)) == DP_CLI_HELP);
        args[1] = L"--version";
        CHECK(dp_parse_cli(2, args, &config, error, sizeof(error)) == DP_CLI_VERSION);
        args[1] = L"--unknown";
        CHECK(dp_parse_cli(2, args, &config, error, sizeof(error)) == DP_CLI_ERROR);
        args[1] = L"--drive";
        CHECK(dp_parse_cli(2, args, &config, error, sizeof(error)) == DP_CLI_ERROR);
        args[1] = L"--size=1M";
        CHECK(dp_parse_cli(2, args, &config, error, sizeof(error)) == DP_CLI_ERROR);
        args[1] = NULL;
        CHECK(dp_parse_cli(2, args, &config, error, sizeof(error)) == DP_CLI_ERROR);
    }
    {
        const wchar_t *args[] = {L"diskpulse", L"--block-size", L"8K", L"--queue-depth", L"2",
            L"--threads", L"3", L"--profile", L"rnd4k-q32t1", L"--drive", L"d:\\",
            L"--read-only", L"--json", L"--write-through"};
        CHECK(dp_parse_cli(14, args, &config, error, sizeof(error)) == DP_CLI_RUN);
        CHECK(config.drive == L'D' && config.pattern == DP_ACCESS_RANDOM);
        CHECK(config.block_size == 8192 && config.queue_depth == 2 && config.threads == 3);
        CHECK(config.run_read && !config.run_write && config.output == DP_OUTPUT_JSON && config.write_through);
    }
    for (index = 0; index < profile_count; ++index) {
        const wchar_t *args[] = {L"diskpulse", L"--profile", profiles[index].label};
        CHECK(dp_parse_cli(3, args, &config, error, sizeof(error)) == DP_CLI_RUN);
        CHECK(config.profile_index == index && config.block_size == profiles[index].block_size);
        CHECK(config.queue_depth == profiles[index].queue_depth && config.threads == 1);
        args[2] = profiles[index].id;
        CHECK(dp_parse_cli(3, args, &config, error, sizeof(error)) == DP_CLI_RUN);
    }
    {
        const wchar_t *args[] = {L"diskpulse", L"--size", L"1G", L"--duration", L"5",
            L"--write-budget", L"2G", L"--write-only", L"--csv"};
        CHECK(dp_parse_cli(9, args, &config, error, sizeof(error)) == DP_CLI_RUN);
        CHECK(!config.run_read && config.run_write && config.output == DP_OUTPUT_CSV);
    }
    {
        const wchar_t *args[] = {L"diskpulse", L"--size", L"1T", L"--write-budget", L"1T",
            L"--read-only", L"--duration", L"60", L"--warmup", L"30", L"--block-size", L"512",
            L"--queue-depth", L"32", L"--threads", L"16"};
        CHECK(dp_parse_cli(16, args, &config, error, sizeof(error)) == DP_CLI_RUN);
        CHECK(config.file_size == DP_MAX_FILE_SIZE);
    }
    dp_config_defaults(&config);
    config.queue_depth = 128;
    config.threads = 16;
    CHECK(!dp_config_validate(&config, error, sizeof(error)));
    config.queue_depth = 32;
    config.threads = 1;
    config.block_size = 16 * DP_MIB;
    CHECK(!dp_config_validate(&config, error, sizeof(error)));
    config.queue_depth = 16;
    CHECK(dp_config_validate(&config, error, sizeof(error)));
    dp_config_defaults(&config);
    config.run_read = false;
    config.run_write = false;
    CHECK(!dp_config_validate(&config, error, sizeof(error)));
    dp_config_defaults(&config);
    config.run_write = false;
    config.write_budget = config.file_size;
    CHECK(dp_config_validate(&config, error, sizeof(error)));
    --config.write_budget;
    CHECK(!dp_config_validate(&config, error, sizeof(error)));
    CHECK(!dp_config_validate(NULL, NULL, 0));
    CHECK(dp_parse_cli(0, defaults, &config, error, sizeof(error)) == DP_CLI_ERROR);
    CHECK(dp_parse_cli(65, defaults, &config, error, sizeof(error)) == DP_CLI_ERROR);
    CHECK(dp_parse_cli(1, NULL, &config, error, sizeof(error)) == DP_CLI_ERROR);
    CHECK(dp_parse_cli(1, defaults, NULL, error, sizeof(error)) == DP_CLI_ERROR);
    CHECK(dp_parse_cli(0, defaults, &config, error, 1) == DP_CLI_ERROR && error[0] == '\0');
    CHECK(!dp_disk_info_query(L'?', &disk));
    CHECK(disk.drive == 0 && !disk.alignment_available && !disk.capacity_available && !disk.device_available);
    {
        const wchar_t *args[] = {L"diskpulse", L"--confirm-writes", L"--directory", L"C:\\Users"};
        CHECK(dp_parse_cli(4, args, &config, error, sizeof(error)) == DP_CLI_RUN);
        CHECK(config.confirm_writes && wcscmp(config.directory, L"C:\\Users") == 0);
        args[3] = L"D:\\Users";
        CHECK(dp_parse_cli(4, args, &config, error, sizeof(error)) == DP_CLI_ERROR);
        args[3] = L"C:\\Users\\..\\Windows";
        CHECK(dp_parse_cli(4, args, &config, error, sizeof(error)) == DP_CLI_ERROR);
    }
    {
        const wchar_t *args[] = {L"diskpulse", L"--sync"};
        CHECK(dp_parse_cli(2, args, &config, error, sizeof(error)) == DP_CLI_RUN);
        CHECK(config.synchronous && config.queue_depth == 1 && config.threads == 1);
    }
    return EXIT_SUCCESS;
}
