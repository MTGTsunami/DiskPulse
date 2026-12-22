#ifndef DISKPULSE_HEALTH_FIXTURE_H
#define DISKPULSE_HEALTH_FIXTURE_H
#include <stdint.h>
#include <string.h>
static void fixture_u32(unsigned char *p, uint32_t value)
{
    for (size_t index = 0; index < 4; ++index) { p[index] = (unsigned char)(value >> (8 * index)); }
}
static void fixture_identify(unsigned char data[4096])
{
    memset(data, 0, 4096); data[0] = 0x34; data[1] = 0x12;
    memcpy(data + 4, "PRIVATE_SERIAL_DATA", 19);
    memset(data + 24, ' ', 40); memcpy(data + 24, "Synthetic NVMe", 14);
    memcpy(data + 64, "FW1", 3); fixture_u32(data + 80, 0x00010300);
    data[262] = 7; data[266] = 0x5e; data[267] = 1; /* 350 K */
    data[268] = 0x90; data[269] = 1; /* 400 K */
    data[322] = 1; fixture_u32(data + 516, 1);
}
static void fixture_smart(unsigned char data[512])
{
    memset(data, 0, 512); data[1] = 0x2c; data[2] = 1; /* 300 K = 26.85 C */
    data[3] = 100; data[4] = 10; data[5] = 2;
    data[32] = 1; data[48] = 2; data[64] = 3; data[80] = 4;
    data[176] = 7; /* General errors alone do not classify failing media. */
}
#endif
