#include "health.h"
#include "nvme_compat.h"
#include "test.h"
#include "health_fixture.h"

static const dp_health_field *find_field(const dp_health_device *device, const char *name)
{
    for (size_t index = 0; index < device->field_count; ++index) {
        if (strcmp(device->fields[index].name, name) == 0) { return &device->fields[index]; }
    }
    return NULL;
}

int main(void)
{
    unsigned char bytes[16] = {0}, smart[512], identity[4096], buffer[4145];
    dp_u128 counter;
    dp_health_device device = {0};
    char text[64]; size_t length, payload_length;
    const unsigned char *payload;
    STORAGE_PROTOCOL_DATA_DESCRIPTOR descriptor;
    dp_u128_decode(bytes, &counter);
    CHECK(dp_u128_zero(&counter) && dp_u128_format(&counter, 1, text, sizeof(text)) && strcmp(text, "0") == 0);
    bytes[0] = 1; dp_u128_decode(bytes, &counter);
    CHECK(dp_u128_format(&counter, 512000, text, sizeof(text)) && strcmp(text, "512000") == 0);
    memset(bytes, 255, 8); dp_u128_decode(bytes, &counter);
    CHECK(dp_u128_format(&counter, 1, text, sizeof(text)) && strcmp(text, "18446744073709551615") == 0);
    memset(bytes, 0, sizeof(bytes)); bytes[8] = 1; dp_u128_decode(bytes, &counter);
    CHECK(dp_u128_format(&counter, 1, text, sizeof(text)) && strcmp(text, "18446744073709551616") == 0);
    bytes[0] = 1;
    bytes[8] = 1; dp_u128_decode(bytes, &counter);
    CHECK(dp_u128_format(&counter, 1, text, sizeof(text)) && strcmp(text, "18446744073709551617") == 0);
    CHECK(dp_u128_format(&counter, 512000, text, sizeof(text)) && strcmp(text, "9444732965739290427904000") == 0);
    memset(bytes, 255, sizeof(bytes)); dp_u128_decode(bytes, &counter);
    CHECK(dp_u128_format(&counter, 1, text, sizeof(text)) && strcmp(text, "340282366920938463463374607431768211455") == 0);
    CHECK(dp_u128_format(&counter, 512000, text, sizeof(text)) && strcmp(text, "174224571863520493293247799005065324264960000") == 0);
    CHECK(!dp_u128_format(&counter, 1, text, 39) && text[0] == '\0');
    CHECK(dp_u128_format(&counter, 0, text, sizeof(text)) && strcmp(text, "0") == 0);

    CHECK(dp_health_build_query(DP_HEALTH_SMART, 49, buffer, sizeof(buffer), &length) && length == 560);
    memcpy(&descriptor.ProtocolSpecificData, buffer + 8, 40);
    CHECK(descriptor.ProtocolSpecificData.ProtocolType == ProtocolTypeNvme && descriptor.ProtocolSpecificData.DataType == NVMeDataTypeLogPage);
    CHECK(descriptor.ProtocolSpecificData.ProtocolDataRequestValue == 2 && descriptor.ProtocolSpecificData.ProtocolDataRequestSubValue4 == 1);
    CHECK(!dp_health_build_query((dp_health_operation)3, 49, buffer, sizeof(buffer), &length));
    CHECK(!dp_health_build_query(DP_HEALTH_ERRORS, 50, buffer, sizeof(buffer), &length));
    CHECK(!dp_health_build_query(DP_HEALTH_SMART, 48, buffer, sizeof(buffer), &length));
    CHECK(!dp_health_build_query(DP_HEALTH_IDENTIFY, 49, buffer, 560, &length));
    CHECK(dp_health_build_query(DP_HEALTH_IDENTIFY, 49, buffer, sizeof(buffer), &length) && length == 4144);
    memcpy(&descriptor.ProtocolSpecificData, buffer + 8, 40);
    CHECK(descriptor.ProtocolSpecificData.ProtocolDataRequestSubValue4 == 0);
    /* Independent field-by-field request oracle; no live query is needed. */
    for (unsigned int operation=0; operation<3; ++operation) {
        DWORD words[10];
        CHECK(dp_health_build_query((dp_health_operation)operation,49,buffer,sizeof(buffer),&length));
        memcpy(words,buffer+8,sizeof(words));
        CHECK(words[0]==3 && words[1]==(operation==0 ? 1U : 2U));
        CHECK(words[2]==(operation==1 ? 2U : 1U) && words[3]==0 && words[4]==40);
        CHECK(words[5]==(operation==0 ? 4096U : 512U) && words[6]==0 && words[7]==0 && words[8]==0);
        CHECK(words[9]==(operation==0 ? 0U : 1U) && length==48+words[5]);
    }
    STORAGE_PROTOCOL_DATA_SUBVALUE_GET_LOG_PAGE subvalue = {0};
    subvalue.RetainAsynEvent=1; CHECK(subvalue.AsUlong==1);
    CHECK(dp_health_build_query(DP_HEALTH_SMART, 49, buffer, sizeof(buffer), &length));
    descriptor.Version = descriptor.Size = 48;
    memcpy(&descriptor.ProtocolSpecificData, buffer + 8, 40);
    memcpy(buffer, &descriptor, 48); fixture_smart(buffer + 48);
    CHECK(dp_health_protocol_payload(buffer, 560, 560, DP_HEALTH_SMART, &payload, &payload_length) && payload_length == 512);
    CHECK(!dp_health_protocol_payload(buffer, 560, 561, DP_HEALTH_SMART, &payload, &payload_length));
    CHECK(!dp_health_protocol_payload(buffer, 560, 559, DP_HEALTH_SMART, &payload, &payload_length));
    CHECK(!dp_health_protocol_payload(buffer, 560, 47, DP_HEALTH_SMART, &payload, &payload_length));
    descriptor.Version = 0; memcpy(buffer, &descriptor, 48);
    CHECK(!dp_health_protocol_payload(buffer, 560, 560, DP_HEALTH_SMART, &payload, &payload_length));
    descriptor.Version = 48; descriptor.Size = 560; memcpy(buffer, &descriptor, 48);
    CHECK(!dp_health_protocol_payload(buffer, 560, 560, DP_HEALTH_SMART, &payload, &payload_length));
    descriptor.Size = 48; descriptor.ProtocolSpecificData.ProtocolDataOffset = UINT32_MAX; memcpy(buffer, &descriptor, 48);
    CHECK(!dp_health_protocol_payload(buffer, 560, 560, DP_HEALTH_SMART, &payload, &payload_length));
    descriptor.ProtocolSpecificData.ProtocolDataOffset = 41; memcpy(buffer, &descriptor, 48);
    CHECK(!dp_health_protocol_payload(buffer, 560, 560, DP_HEALTH_SMART, &payload, &payload_length));
    descriptor.ProtocolSpecificData.ProtocolDataOffset = 40; descriptor.ProtocolSpecificData.ProtocolDataLength = UINT32_MAX; memcpy(buffer, &descriptor, 48);
    CHECK(!dp_health_protocol_payload(buffer, 560, 560, DP_HEALTH_SMART, &payload, &payload_length));
    descriptor.ProtocolSpecificData.ProtocolDataLength = 512; descriptor.ProtocolSpecificData.ProtocolType = ProtocolTypeAta; memcpy(buffer, &descriptor, 48);
    CHECK(!dp_health_protocol_payload(buffer, 560, 560, DP_HEALTH_SMART, &payload, &payload_length));
    descriptor.ProtocolSpecificData.ProtocolType = ProtocolTypeNvme; memcpy(buffer + 1, &descriptor, 48); fixture_smart(buffer + 49);
    CHECK(dp_health_protocol_payload(buffer + 1, 560, 560, DP_HEALTH_SMART, &payload, &payload_length)); /* Unaligned base is safe. */

    fixture_identify(identity); fixture_smart(smart);
    CHECK(dp_health_parse_identify(identity, sizeof(identity), &device.identity));
    CHECK(device.identity.error_entries == 8 && strcmp(device.identity.model, "Synthetic NVMe") == 0);
    identity[262]=0; CHECK(dp_health_parse_identify(identity,sizeof(identity),&device.identity) && device.identity.elpe_raw==0 && device.identity.error_entries==1);
    identity[262]=62; CHECK(dp_health_parse_identify(identity,sizeof(identity),&device.identity) && device.identity.elpe_raw==62 && device.identity.error_entries==63);
    identity[262]=63; CHECK(dp_health_parse_identify(identity,sizeof(identity),&device.identity) && device.identity.elpe_raw==63 && device.identity.error_entries==64);
    identity[262]=255; CHECK(dp_health_parse_identify(identity,sizeof(identity),&device.identity) && device.identity.elpe_raw==255 && device.identity.error_entries==256);
    identity[262]=7; CHECK(dp_health_parse_identify(identity,sizeof(identity),&device.identity));
    CHECK(device.identity.warning_temperature == 350 && device.identity.thermal_management);
    device.smart_query.state = DP_HEALTH_AVAILABLE;
    CHECK(dp_health_parse_smart(smart, 512, &device));
    CHECK(device.assessment == DP_HEALTH_NO_WARNINGS);
    CHECK(strcmp(find_field(&device, "composite_temperature")->value, "26.85") == 0);
    CHECK(strcmp(find_field(&device, "data_read_bytes_upper_quantized")->value, "512000") == 0);
    CHECK(strcmp(find_field(&device, "host_read_commands")->raw, "3") == 0);
    CHECK(find_field(&device, "temperature_sensor_1")->state == DP_HEALTH_NOT_REPORTED);
    CHECK(find_field(&device, "thermal_time_1")->state == DP_HEALTH_UNKNOWN);
    smart[200] = 0xff; smart[201] = 0xff; smart[216] = 1;
    CHECK(dp_health_parse_smart(smart, 512, &device));
    CHECK(find_field(&device, "temperature_sensor_1")->state == DP_HEALTH_INVALID);
    CHECK(find_field(&device, "thermal_transition_count_1")->state == DP_HEALTH_AVAILABLE);
    memset(smart + 32, 0, 16); memset(smart + 64, 0, 16);
    CHECK(dp_health_parse_smart(smart, 512, &device));
    CHECK(find_field(&device, "data_units_read")->state == DP_HEALTH_NOT_REPORTED);
    CHECK(strcmp(find_field(&device, "data_units_read")->raw, "0") == 0);
    CHECK(find_field(&device, "host_read_commands")->state == DP_HEALTH_AVAILABLE && strcmp(find_field(&device, "host_read_commands")->value, "0") == 0);
    smart[5] = 255; CHECK(dp_health_parse_smart(smart, 512, &device));
    CHECK(strcmp(find_field(&device, "percentage_used")->raw, "255") == 0 && device.assessment == DP_HEALTH_WARNING);
    CHECK(strcmp(find_field(&device, "estimated_remaining_endurance")->value, "0") == 0);
    fixture_smart(smart);
    for (unsigned int bit = 0; bit < 8; ++bit) {
        smart[0] = (unsigned char)(1U << bit); CHECK(dp_health_parse_smart(smart, 512, &device));
        CHECK(device.assessment == (bit >= 2 && bit <= 4 ? DP_HEALTH_CRITICAL : DP_HEALTH_WARNING));
    }
    device.identity.version = 0x00010400; smart[0] = 0x20;
    CHECK(dp_health_parse_smart(smart, 512, &device) && device.assessment == DP_HEALTH_CRITICAL);
    fixture_smart(smart); smart[1] = 0x90; smart[2] = 1;
    CHECK(dp_health_parse_smart(smart, 512, &device) && device.assessment == DP_HEALTH_CRITICAL);
    fixture_smart(smart); smart[160] = 1;
    CHECK(dp_health_parse_smart(smart, 512, &device) && device.assessment == DP_HEALTH_WARNING);
    fixture_smart(smart); smart[3] = 101;
    CHECK(dp_health_parse_smart(smart, 512, &device) && device.assessment == DP_HEALTH_INSUFFICIENT);
    CHECK(!dp_health_parse_smart(smart, 511, &device) && device.assessment == DP_HEALTH_INSUFFICIENT);
    CHECK(device.fields[0].raw[0] == '\0');
    memset(smart, 0, sizeof(smart)); CHECK(!dp_health_parse_smart(smart, 512, &device));
    memset(smart, 255, sizeof(smart)); CHECK(!dp_health_parse_smart(smart, 512, &device));

    memset(buffer, 0, 512); buffer[0] = 1; buffer[8] = 1; buffer[10] = 1;
    buffer[12] = 2; buffer[13] = 4; buffer[24] = 1; /* SCT=2, SC=1, LBA=0 */
    CHECK(dp_health_parse_errors(buffer, 512, &device.identity, &device));
    CHECK(device.error_count == 8 && device.errors[0].valid && device.errors[0].lba_applicable && device.errors[0].raw_lba == 0);
    CHECK(!device.errors[1].valid && device.errors[0].status_type == 2);
    CHECK(device.errors[0].submission_queue_id==1 && device.errors[0].command_id==1 && device.errors[0].parameter_error_location_raw==0);
    buffer[12]=4; buffer[13]=0x40; buffer[14]=0xff; buffer[15]=0xff;
    CHECK(dp_health_parse_errors(buffer,512,&device.identity,&device));
    CHECK(device.errors[0].status==0x4004 && device.errors[0].status_type==0 && device.errors[0].status_code==2 && !device.errors[0].lba_applicable);
    CHECK(device.errors[0].parameter_error_location_raw==UINT16_MAX && strcmp(dp_nvme_status_description(0,2),"Invalid Field in Command")==0);
    fixture_u32(buffer + 24, UINT32_MAX);
    CHECK(dp_health_parse_errors(buffer, 512, &device.identity, &device) && !device.errors[0].namespace_valid && !device.errors[0].lba_applicable);
    fixture_u32(buffer + 24, 1); memset(buffer + 16, 255, 8);
    CHECK(dp_health_parse_errors(buffer, 512, &device.identity, &device) && !device.errors[0].lba_applicable);
    memset(buffer + 16, 0, 8);
    buffer[13] = 0; CHECK(dp_health_parse_errors(buffer, 512, &device.identity, &device));
    CHECK(!device.errors[0].lba_applicable);
    CHECK(!dp_health_parse_errors(buffer, 511, &device.identity, &device));
    device.identity.error_entries = 1;
    CHECK(!dp_health_parse_errors(buffer, 512, &device.identity, &device));
    CHECK(dp_health_parse_errors(buffer, 64, &device.identity, &device));
    CHECK(!dp_health_parse_identify(identity, 4095, &device.identity) && !device.identity.valid);
    return EXIT_SUCCESS;
}
