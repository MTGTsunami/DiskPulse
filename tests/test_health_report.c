#include "health.h"
#include "test.h"
#include "health_fixture.h"
#include <fcntl.h>
#include <io.h>

int main(int argc, char *argv[])
{
    dp_health_report *report = calloc(1, sizeof(*report));
    char *text = malloc(DP_HEALTH_EXPORT_CAPACITY);
    unsigned char identify[4096], smart[512];
    size_t length;
    char small[32];
    CHECK(report != NULL && text != NULL);
    if (argc == 2) { CHECK(_setmode(_fileno(stdout), _O_BINARY) != -1); }
    report->options.by_drive = true; report->options.drive = L'F'; report->device_count = 1;
    dp_health_device *device = &report->devices[0];
    fixture_identify(identify); fixture_smart(smart);
    CHECK(dp_health_parse_identify(identify, sizeof(identify), &device->identity));
    memset(smart + 32, 255, 16); /* Exact maximum counter and >128-bit byte product. */
    smart[1] = 250; smart[2] = 0; /* Negative Celsius must remain a numeric string in CSV. */
    device->smart_query.state = DP_HEALTH_AVAILABLE;
    CHECK(dp_health_parse_smart(smart, sizeof(smart), device));
    device->scope = "controller"; device->metadata.number = 1; device->number_verified = true;
    device->metadata.metadata_available = true;
    (void)snprintf(device->metadata.model, sizeof(device->metadata.model), "  =model,\"quoted\"");
    (void)snprintf(device->metadata.firmware, sizeof(device->metadata.firmware), "%s", device->identity.firmware);
    (void)snprintf(device->metadata.bus, sizeof(device->metadata.bus), "NVMe");
    CHECK(dp_health_serialize(report, DP_OUTPUT_JSON, text, DP_HEALTH_EXPORT_CAPACITY, &length));
    CHECK(length == strlen(text) && strstr(text, "PRIVATE_SERIAL_DATA") == NULL);
    CHECK(strstr(text, "340282366920938463463374607431768211455") != NULL);
    CHECK(strstr(text, "174224571863520493293247799005065324264960000") != NULL);
    CHECK(strstr(text, "\\\"quoted\\\"") != NULL && strstr(text, "\"value\":\"-23.15\"") != NULL);
    if (argc == 2 && strcmp(argv[1], "--json-fixture") == 0) { (void)fwrite(text, 1, length, stdout); free(text); free(report); return EXIT_SUCCESS; }
    CHECK(!dp_health_serialize(report, DP_OUTPUT_JSON, small, sizeof(small), &length) && length == 0 && small[0] == '\0');
    CHECK(dp_health_serialize(report, DP_OUTPUT_CSV, text, DP_HEALTH_EXPORT_CAPACITY, &length));
    CHECK(strstr(text, "\"'  =model,\"\"quoted\"\"\"") != NULL);
    CHECK(strstr(text, "\"-23.15\"") != NULL && strstr(text, "\"'-23.15\"") == NULL);
    CHECK(strstr(text, "PRIVATE_SERIAL_DATA") == NULL);
    if (argc == 2 && strcmp(argv[1], "--csv-fixture") == 0) { (void)fwrite(text, 1, length, stdout); free(text); free(report); return EXIT_SUCCESS; }
    report->device_count = DP_MAX_DISKS + 1;
    CHECK(!dp_health_serialize(report, DP_OUTPUT_JSON, text, DP_HEALTH_EXPORT_CAPACITY, &length));
    free(text); free(report);
    return EXIT_SUCCESS;
}
