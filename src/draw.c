/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "hal.h"
#include "ds1302.h"
#include "settings.h"
#include "clock.h"
#include "draw.h"

#define COLOR_PERIOD   200       /* in 10 ms */
#define TIME_PAGE      100       /* in 100 ms */
#define OTHER_PAGE     30

const __code uint8_t digits[10] = {
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
};

uint8_t seg[4];
uint8_t flash, color_page;
static uint8_t blink;
static uint8_t color_left = COLOR_PERIOD, color_phase;
static __idata uint8_t page, page_left;

void draw_begin(void)
{
    uint8_t i;

    for (i = 0; i < 4; i++)
        seg[i] = 0;
    flash = 0;
    color_page = PAGE_TIME;
}

void draw_end(void)
{
    uint8_t i, color;

    for (i = 0; i < 4; i++) {
        if (cfg.color_mode == 1)
            color = cfg.color[color_page] & 7;
        else if (cfg.color_mode == 2)
            color = cfg.color[i] >> 4;
        else if (cfg.color_mode == 3)
            color = 1 + color_phase;
        else
            color = 1 + (uint8_t)(color_phase + 2 * i) % 7;
        disp_rgb[i] = color;
        /* 250 ms on, 250 ms off; colon, dash and PM stay lit */
        disp_seg[i] = (blink >= 25 && (flash & (1 << i))) ? seg[i] & DP : seg[i];
    }
}

void draw_all_lit(void)
{
    uint8_t i;

    for (i = 0; i < 4; i++) {
        disp_rgb[i] = WHITE;
        disp_seg[i] = 0xFF;
    }
}

void draw_flash_restart(void)
{
    blink = 0;
}

void draw_tick(void)
{
    if (++blink >= 50)
        blink = 0;
    if (!--color_left) {
        color_left = COLOR_PERIOD;
        color_phase = (color_phase + 1) % 7;
    }
}

void put2(uint8_t at, uint8_t v, uint8_t zero)
{
    seg[at] = (v >= 10 || zero) ? digits[v / 10] : 0;
    seg[at + 1] = digits[v % 10];
}

void draw_time(uint8_t hour, uint8_t min, uint8_t colon)
{
    uint8_t pm = 0;

    if (!cfg.h24) {
        if (hour >= 12) {
            pm = DP;
            hour -= 12;
        }
        if (!hour)
            hour = 12;
    }
    put2(0, hour, 0);
    put2(2, min, 1);
    seg[0] |= pm;
    if (colon)
        seg[1] |= DP;
}

void draw_date(void)
{
    put2(0, rtc.month, 0);
    put2(2, rtc.day, 1);
    seg[2] |= DP;
}

void draw_temp(void)
{
    int t = clock_temperature();
    uint8_t n = t < 0 ? -t : t;          /* at most 201 (F) */

    seg[2] = digits[n % 10];
    if (n >= 10)
        seg[1] = digits[n / 10 % 10];
    if (n >= 100)
        seg[0] = digits[n / 100];
    if (t < 0)
        seg[n >= 10 ? 0 : 1] = G_DASH;
    seg[3] = (cfg.fahrenheit ? G_F : G_C) | DP;
}

void draw_week(void)
{
    seg[1] = G_DASH;
    seg[2] = digits[rtc.wday];
    seg[3] = G_DASH;
}

void draw_page(uint8_t p)
{
    if (p == PAGE_TIME)
        draw_time(rtc.hour, rtc.min, 1);
    else if (p == PAGE_TEMP)
        draw_temp();
    else if (p == PAGE_DATE)
        draw_date();
    else
        draw_week();
}

void draw_on_off(uint8_t on)
{
    seg[0] = on ? G_O : G_DASH;
    seg[1] = on ? G_N : G_DASH;
}

/* "dC- 3" style: two letters, dash, number */
void draw_choice(uint8_t first, uint8_t second, uint8_t n)
{
    seg[0] = first;
    seg[1] = second;
    seg[2] = DP;
    seg[3] = digits[n];
    flash = 0x08;
}

/* ---- Page cycle ---- */
/* Pages shown for each dP setting, as bits */
static const __code uint8_t page_set[4] = {
    1 << PAGE_TIME,
    1 << PAGE_TIME | 1 << PAGE_TEMP,
    1 << PAGE_TIME | 1 << PAGE_DATE | 1 << PAGE_WEEK,
    0x0F
};

void pages_restart(void)
{
    page = PAGE_TIME;
    page_left = TIME_PAGE;
}

void pages_tick(void)
{
    if (--page_left)
        return;
    do
        page = (page + 1) & 3;
    while (!(page_set[cfg.pages - 1] & (1 << page)));
    page_left = page == PAGE_TIME ? TIME_PAGE : OTHER_PAGE;
}

void pages_draw(void)
{
    color_page = page;
    if (page == PAGE_TIME)
        draw_time(rtc.hour, rtc.min, !(rtc.sec & 1));
    else
        draw_page(page);
}
