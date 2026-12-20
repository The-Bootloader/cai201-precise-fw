/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* src/dst.c on the computer, for test/dst_test.py */
#define __code
#define __xdata
#define DST
#include "../src/dst.c"

rtc_t rtc;
settings_t cfg;
int saves, writes;
void settings_save(void) { saves++; }
void rtc_write_hour(void) { writes++; }
void rtc_write_date(void) { writes++; }
uint8_t days_in_month(void)
{
    static const uint8_t n[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return n[rtc.month - 1] + (rtc.month == 2 && rtc.year % 4 == 0);
}
void put(int y, int mo, int d, int h, int m, int s, int wday)
{
    rtc.year = y; rtc.month = mo; rtc.day = d; rtc.hour = h; rtc.min = m; rtc.sec = s; rtc.wday = wday;
}
int get(int i) { return (int[]){ rtc.year, rtc.month, rtc.day, rtc.hour, rtc.min, rtc.sec, cfg.dst_on }[i]; }
void schedule(int n, int on) { cfg.dst = n; cfg.dst_on = on; }
int last(void) { return DST_MAX; }
