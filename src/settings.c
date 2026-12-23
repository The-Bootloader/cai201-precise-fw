/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "hal.h"
#include "settings.h"
#include "ui.h"

__xdata settings_t cfg;

static const __code settings_t defaults = {
    SETTINGS_MAGIC,
    1, 1, 1, 0, 3, 0, 0,         /* 24 h, daily, automatic brightness, Celsius, brightness 3,
                                    voice on */
    7, 7,                        /* hourly beep off: the same hour twice */
    1, 3, { { 8, 0, 0 }, { 8, 0, 0 }, { 8, 0, 0 }, { 8, 0, 0 }, { 8, 0, 0 } },
    0,
    { RED << 4 | RED, GREEN << 4 | GREEN, BLUE << 4 | BLUE, (RED | GREEN) << 4 | RED | GREEN },
    0, 4, 0, 0, 0, { 0, 0, 0, 0, 0 }, 0, 0
};

static uint8_t checksum(void)
{
    const __xdata uint8_t *p = (const __xdata uint8_t *)&cfg;
    uint8_t i, s = 0x5A;

    for (i = 0; i < RTC_RAM_SIZE - 1; i++)
        s = (uint8_t)(s << 1 | s >> 7) ^ *p++;
    return s;
}

void settings_save(void)
{
    cfg.sum = checksum();
    rtc_ram_write((const __xdata uint8_t *)&cfg);
}

void settings_reset(void)
{
    cfg = defaults;
    cfg.pages = ui_default_pages;
    settings_save();
}

#if defined(MCU_STC8G) && !defined(VOICE)      /* no STC15W clock ran the old layouts; VOICE: no room */
#define CONVERT
/* V6: the same layout, but old data in what is 0 now. V5: colours in 16-19 (page) and 20-23 (digit), tune and pages 24, time_corr 25 in 0.1 s, 26-29 not
   used any more. V4: the same. V3: time_corr in half seconds.
   V2: time_corr in seconds, and whole bytes for color_mode (16), pages (27), mute (28), a spare one (29). */
static void convert(void)
{
    __xdata uint8_t *p = (__xdata uint8_t *)&cfg;
    uint8_t i;
    static __xdata int corr;             /* direct RAM is full */

    if (cfg.magic == SETTINGS_V2) {
        p[4] |= p[16] << 3;
        p[25] |= p[27] << 4;
        for (i = 16; i < 26; i++)
            p[i] = p[i + 1];
        p[25] *= 2;
        cfg.mute = p[28] & 1;
    }
    if (cfg.magic < SETTINGS_V6) {
        corr = (int8_t)p[25] * 10;
        if (cfg.magic < SETTINGS_V4)
            corr *= 5;
        for (i = 16; i < 20; i++)
            p[i] |= p[i + 4] << 4;
        p[20] = p[24];
        cfg.time_corr = corr;
        cfg.t0 = 0;
    }
    cfg.spare_bit = 0;
    for (i = 23; i < 29; i++)            /* dst, spare */
        p[i] = 0;
    cfg.magic = SETTINGS_MAGIC;
    settings_save();
}
#endif

void settings_load(void)
{
    rtc_ram_read((__xdata uint8_t *)&cfg);
#ifdef CONVERT
    if (cfg.magic >= SETTINGS_V2 && cfg.magic <= SETTINGS_V6 && cfg.sum == checksum())
        convert();
#endif
    if (cfg.magic != SETTINGS_MAGIC || cfg.sum != checksum())
        settings_reset();
}
