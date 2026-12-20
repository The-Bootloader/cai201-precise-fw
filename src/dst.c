/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "ds1302.h"
#include "settings.h"
#include "draw.h"
#include "dst.h"

/* Name; start of summer time: month, first possible day, hour; end: the same. The change is on the
   first Sunday (FRI: Friday) from that day on. Hours are in winter time, -1 = 23:00 the day before.
   Same order as in web/clock.html and test/dst_test.py. */
#define FRI 0x80
#define PREV 0xFF
const __code uint8_t dst_rules[DST_MAX][8] = {
    { G_G, G_B,  3, 25, 1,        10, 25, 1 },           /* Western Europe: UK, Ireland, Portugal */
    { G_E, G_U,  3, 25, 2,        10, 25, 2 },           /* Central Europe */
    { G_E, G_E,  3, 25, 3,        10, 25, 3 },           /* Eastern Europe */
    { G_U, G_S,  3, 8, 2,         11, 1, 1 },            /* USA, most of Canada */
    { G_A, G_U,  10, 1, 2,        4, 1, 2 },             /* South-east Australia */
    { G_N, G_Z,  9, 24, 2,        4, 1, 2 },             /* New Zealand */
    { G_C, G_L,  9, 2, 0,         4, 2, PREV },          /* Chile */
    { G_I, G_L,  3, FRI | 23, 2,  10, 25, 1 },           /* Israel */
    { G_E, G_G,  4, FRI | 24, 0,  10, FRI | 26, PREV },  /* Egypt */
    { G_L, G_B,  3, 25, 0,        10, 25, PREV }         /* Lebanon */
};

/* Hours on a scale that only serves to compare moments within a year */
static uint16_t moment(uint8_t month, uint8_t day, int8_t hour)
{
    return (month * 32 + day) * 24 + hour;
}

/* When a rule applies. The day matters, and is right, only in the current month. */
static uint16_t change(const __code uint8_t *r)
{
    uint8_t day = r[1], wday = 7;

    if (day & FRI) {
        day &= ~FRI;
        wday = 5;
    }
    day += (uint8_t)(wday + 35 - day + rtc.day - rtc.wday) % 7;
    return moment(r[0], day, r[2]);
}

/* Is it summer time, if rtc is ahead of winter time by that many hours? */
static uint8_t summer(uint8_t ahead)
{
    static __xdata uint16_t now, start, end;             /* direct RAM is full */

    if (!cfg.dst)
        return 0;
    now = moment(rtc.month, rtc.day, rtc.hour - ahead);
    start = change(dst_rules[cfg.dst - 1] + 2);
    end = change(dst_rules[cfg.dst - 1] + 5);
    if (start < end)
        return now >= start && now < end;
    return now >= start || now < end;
}

/* The hour that comes twice counts as the first one, still summer time. */
void dst_set(void)
{
    uint8_t on = summer(1);

    if (on != cfg.dst_on) {
        cfg.dst_on = on;
        settings_save();                 /* at once: it belongs to the time just set */
    }
}

void dst_check(void)
{
    uint8_t on = summer(cfg.dst_on);

    if (on == cfg.dst_on || rtc.sec >= 50)               /* not while the minute may change */
        return;
    cfg.dst_on = on;
    if (on) {
        if (++rtc.hour == 24) {
            rtc.hour = 0;
            if (++rtc.day > days_in_month()) {
                rtc.day = 1;
                if (++rtc.month == 13) {     /* possible after a long time without power */
                    rtc.month = 1;
                    rtc.year++;
                }
            }
        }
    } else if (rtc.hour-- == 0) {
        rtc.hour = 23;
        if (!--rtc.day) {
            if (!--rtc.month) {
                rtc.month = 12;
                rtc.year--;
            }
            rtc.day = days_in_month();
        }
    }
    rtc_write_hour();                    /* the seconds run on undisturbed */
    rtc_write_date();
    settings_save();
}
