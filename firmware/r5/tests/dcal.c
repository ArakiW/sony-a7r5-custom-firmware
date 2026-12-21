/* Host ASan/UBSan unit tests for DCL2 v2 Display Color Calibration codec. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "r5_dcal.h"

static uint32_t crc32_ieee_test(const uint8_t *p, size_t n) {
    uint32_t c = ~0u;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (unsigned b = 0; b < 8u; b++)
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return ~c;
}

static void put16_t(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32_t(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

int main(int argc, char **argv) {
    /* 1. Empty identity file round-trip */
    uint8_t buf[DCAL_FILE_SIZE];
    r5_dcal_encode_empty(buf);
    struct r5_dcal_profile lcd;
    uint32_t master = 99u;
    assert(r5_dcal_parse(buf, sizeof(buf), &lcd, &master) == 0);
    assert(master == 0u && lcd.flags == 0u);
    assert(lcd.gain_q8[0] == 256u && lcd.gain_q8[1] == 256u && lcd.gain_q8[2] == 256u);
    assert(lcd.mtx2[0] == 512 && lcd.mtx2[4] == 512 && lcd.mtx2[8] == 512 && lcd.mtx2[1] == 0);
    assert(lcd.gamma[0][0] == 1024u && lcd.gamma[2][48] == 1024u);

    /* 2. Full DCL2 v2 active profile round-trip */
    put32_t(buf + 16, 1u);
    uint8_t *lp = buf + 32;
    uint32_t all_flags = DCAL_F_ENABLE | DCAL_F_GAIN | DCAL_F_MTX2 | DCAL_F_GAMMA_DIRECT |
                         DCAL_F_CHROMA4Q_CUSTOM | DCAL_F_ENH8_CUSTOM | DCAL_F_DSI_WRCABC;
    put32_t(lp + 0, all_flags);
    put16_t(lp + 4, 240u); put16_t(lp + 6, 256u); put16_t(lp + 8, 270u);
    int16_t m[9] = {500, 12, -8, -4, 515, 6, 3, -9, 520};
    for (int i = 0; i < 9; i++) put16_t(lp + 10 + i * 2, (uint16_t)m[i]);
    for (int c = 0; c < 3; c++)
        for (int i = 0; i < 49; i++)
            put16_t(lp + 28 + (c * 49 + i) * 2, (uint16_t)(i * 40 + c * 5));
    memcpy(lp + 324, "R5-LCD-V14", 11);
    for (int i = 0; i < 32; i++) lp[340 + i] = (uint8_t)(0x20 + i);
    lp[372] = 1u;
    for (int i = 0; i < 8; i++) lp[373 + i] = (uint8_t)(i + 3);
    lp[381] = 0x00u;
    put32_t(buf + 12, crc32_ieee_test(buf + 16, DCAL_FILE_SIZE - 16));

    assert(r5_dcal_parse(buf, sizeof(buf), &lcd, &master) == 0);
    assert(master == 1u && lcd.flags == all_flags);
    assert(lcd.gain_q8[0] == 240u && lcd.gain_q8[2] == 270u);
    assert(lcd.mtx2[0] == 500 && lcd.mtx2[2] == -8 && lcd.mtx2[8] == 520);
    assert(lcd.gamma[1][48] == 48u * 40u + 5u);
    assert(strcmp(lcd.name, "R5-LCD-V14") == 0);
    assert(lcd.chroma4q[0] == 0x20u && lcd.chroma4q[31] == 0x3fu);
    assert(lcd.enh_en == 1u && lcd.enh8[7] == 10u && lcd.dsi_wrcabc == 0u);

    /* 3. Rejection checks: bad CRC, wrong length, bad magic, out-of-range gain/mtx2/gamma */
    uint8_t bad[DCAL_FILE_SIZE];
    memcpy(bad, buf, sizeof(bad)); bad[200] ^= 1u;
    assert(r5_dcal_parse(bad, sizeof(bad), &lcd, &master) != 0);
    assert(r5_dcal_parse(buf, sizeof(buf) - 1, &lcd, &master) != 0);
    memcpy(bad, buf, sizeof(bad)); bad[0] = 'X';
    assert(r5_dcal_parse(bad, sizeof(bad), &lcd, &master) != 0);
    /* Out-of-range gain = 0 */
    memcpy(bad, buf, sizeof(bad)); put16_t(bad + 32 + 4, 0u);
    put32_t(bad + 12, crc32_ieee_test(bad + 16, DCAL_FILE_SIZE - 16));
    assert(r5_dcal_parse(bad, sizeof(bad), &lcd, &master) != 0);
    /* Out-of-range mtx2 = 1024 */
    memcpy(bad, buf, sizeof(bad)); put16_t(bad + 32 + 10, 1024u);
    put32_t(bad + 12, crc32_ieee_test(bad + 16, DCAL_FILE_SIZE - 16));
    assert(r5_dcal_parse(bad, sizeof(bad), &lcd, &master) != 0);
    /* Out-of-range gamma = 2048 */
    memcpy(bad, buf, sizeof(bad)); put16_t(bad + 32 + 28, 2048u);
    put32_t(bad + 12, crc32_ieee_test(bad + 16, DCAL_FILE_SIZE - 16));
    assert(r5_dcal_parse(bad, sizeof(bad), &lcd, &master) != 0);

    /* 4. Optional real DCAL.BIN file check */
    if (argc > 1) {
        FILE *f = fopen(argv[1], "rb");
        assert(f != NULL);
        uint8_t real[DCAL_FILE_SIZE + 4];
        size_t n = fread(real, 1, sizeof(real), f);
        fclose(f);
        assert(n == DCAL_FILE_SIZE);
        assert(r5_dcal_parse(real, n, &lcd, &master) == 0);
        assert(master == 1u && (lcd.flags & DCAL_F_ENABLE) != 0u);
        printf("REAL_DCAL_OK name=%s flags=0x%x gain=(%u,%u,%u) dsi=0x%02x\n",
               lcd.name, lcd.flags, lcd.gain_q8[0], lcd.gain_q8[1], lcd.gain_q8[2], lcd.dsi_wrcabc);
    }

    puts("DCAL_HOST_TEST PASS");
    return 0;
}
