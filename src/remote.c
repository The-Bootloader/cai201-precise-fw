/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "hal.h"
#include "ds1302.h"
#include "music.h"
#include "settings.h"
#include "clock.h"
#include "light.h"
#include "dst.h"
#include "remote.h"

/* Sections, in this order */
#define HAS_TIME    0x01
#define HAS_ALARMS  0x02
#define HAS_OPTIONS 0x04
#define HAS_COLORS  0x08

static __idata uint8_t at, bad;

static uint8_t take(uint8_t lowest, uint8_t highest)
{
    uint8_t v = light_frame[at++];

    if (v < lowest || v > highest)
        bad = 1;
    return v;
}

uint8_t remote_apply(void)
{
    uint8_t i, v, n, has;
    __xdata uint8_t *p;
    int corr;

    at = 1;
    bad = 0;
    has = take(1, 0x0F);
    if (has & HAS_TIME) {
        rtc.year = take(0, 99);
        rtc.month = take(1, 12);
        rtc.day = take(1, 31);
        rtc.hour = take(0, 23);
        rtc.min = take(0, 59);
        rtc.sec = take(0, 59);
        if (bad || rtc.day > days_in_month())
            bad = 1;
    }
    if (has & HAS_ALARMS) {
        v = take(0, 255);
        n = v & 0x7F;
        if (n < 1 || n > MAX_ALARMS) {
            bad = 1;
            n = 0;
        }
        cfg.daily = v >> 7;
        cfg.alarms = n;
        p = (__xdata uint8_t *)cfg.alarm;  /* the byte sent is alarm_t's first one: hour, on in bit 5 */
        for (i = 0; i < n; i++) {
            v = take(0, 0x20 | 23);
            if ((v & 0x1F) > 23)
                bad = 1;
            *p++ = v;
            *p++ = take(0, 59);
        }
    }
    if (has & HAS_OPTIONS) {
        v = take(0, 0x7F);
        cfg.h24 = v & 1;
        cfg.auto_bright = v >> 1 & 1;
        cfg.fahrenheit = v >> 2 & 1;
        cfg.bright = v >> 3 & 3;
        if (!(v >> 3 & 3))
            bad = 1;
        cfg.pages = (v >> 5 & 3) + 1;
        v = take(0, 255);                /* the schedule's bits 2-3, then 0-1, above the hours */
        n = take(0, 255);
        cfg.chime_from = v & 0x1F;
        cfg.chime_to = n & 0x1F;
        if ((v & 0x1F) > 23 || (n & 0x1F) > 23)
            bad = 1;
        v = (v >> 5) << 2 | n >> 5;
        if (v > DST_MAX)
            bad = 1;
        cfg.dst = v;
        cfg.temp_offset = (int8_t)(take(0, 18) - 9);
        v = take(0, 255);
        corr = (v & 7) << 8 | take(0, 255);
        v >>= 4;
        if (v >= ALARM_TUNES)
            bad = 1;
        cfg.tune = v;
        if (corr > 2 * MAX_CORR)
            bad = 1;
        cfg.time_corr = corr - MAX_CORR;
        v = take(0, T0_MAX);
#ifdef TCOMP
        cfg.t0 = v;
#endif
    }
    if (has & HAS_COLORS) {
        cfg.color_mode = take(1, 4);
        for (i = 0; i < 4; i++) {
            v = take(0x11, 0x77);
            cfg.color[i] = v;
            if (!(v & 7))
                bad = 1;
        }
    }
    if (bad || at != light_length + 1) {
        rtc_read();                      /* back to what was there */
        settings_load();
        return 0;
    }
    if (has & HAS_TIME)
        clock_set_time();
    dst_set();                           /* the schedule may be new */
    settings_save();
    return 1;
}
