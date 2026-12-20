/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "hal.h"
#include "ds1302.h"
#include "music.h"
#include "settings.h"
#include "clock.h"
#include "draw.h"
#include "voice.h"
#include "dst.h"
#include "fields.h"

uint8_t field_id;
static uint8_t sub;              /* colour selection 1..4 within F_COLOR */

void field_select(uint8_t id)
{
    music_stop();                /* a melody preview may be playing */
    draw_flash_restart();
    field_id = id;
    sub = 0;
}

/* Fields of unused alarms, and F_COLOR on the single-colour display, are skipped. */
void field_next(void)
{
    uint8_t id = field_id;

    if (id == F_COLOR && cfg.color_mode <= 2 && sub < 4) {
        sub++;
        draw_flash_restart();
        return;
    }
    id++;
    if (id >= F_ALARM + 3 * cfg.alarms && id < F_DAILY)
        id = F_DAILY;
    if (id == F_COLOR && hal_tm1650)
        id++;
#ifndef VOICE
    if (id == F_VOICE)
        id++;
#endif
#ifndef TCOMP
    if (id == F_T0)
        id++;
#endif
#ifndef DST
    if (id == F_DST)
        id++;
#endif
    field_select(id);
}

#ifdef VOICE
uint8_t field_prompt(void)
{
    static const __code uint8_t basic[] = {          /* F_YEAR .. F_ALARMS */
        SAY_YEAR, SAY_MONTH, SAY_DAY, SAY_HOUR, SAY_MINUTE, SAY_CLOCK_DISPLAY,
        SAY_CHIME_START, SAY_CHIME_END, SAY_ALARMS
    };
    static const __code uint8_t other[] = {          /* F_DAILY .. F_PAGES */
        SAY_ALARM_DAY, SAY_AUTOMATIC_BRIGHTNESS, SAY_BRIGHTNESS, SAY_TEMPERATURE,
        SAY_TEMPERATURE_DISPLAY, SAY_NOTHING, SAY_MELODY, SAY_VOICE, SAY_CORRECTION,
        SAY_NOTHING, SAY_NOTHING, SAY_NOTHING, SAY_DISPLAY
    };

    if (field_id <= F_ALARMS)
        return basic[field_id];
    if (field_id >= F_DAILY)
        return other[field_id - F_DAILY];
    return (field_id - F_ALARM) % 3 == 1 ? SAY_HOUR : SAY_MINUTE;
}
#endif

void field_draw(void)
{
    uint8_t n, part;
    int c;

    if (field_id >= F_ALARM && field_id < F_DAILY) {
        n = field_id - F_ALARM;
        part = n % 3;
        n /= 3;
        if (part == 0) {
            draw_on_off(cfg.alarm[n].on);
            seg[1] |= DP;
            seg[2] = G_A;
            seg[3] = digits[n + 1];
            flash = 0x03;
        } else {
            draw_time(cfg.alarm[n].hour, cfg.alarm[n].min, 1);
            flash = part == 1 ? 0x03 : 0x0C;
        }
        return;
    }

    switch (field_id) {
    case F_YEAR:
        put2(0, 20, 1);
        put2(2, rtc.year, 1);
        flash = 0x0C;
        break;
    case F_MONTH:
    case F_DAY:
        draw_date();
        flash = field_id == F_MONTH ? 0x03 : 0x0C;
        break;
    case F_HOUR:
    case F_MIN:
        draw_time(rtc.hour, rtc.min, 1);
        flash = field_id == F_HOUR ? 0x03 : 0x0C;
        break;
    case F_H24:
        put2(0, cfg.h24 ? 24 : 12, 1);
        seg[2] = G_H;
        flash = 0x0F;
        break;
    case F_CHIME_FROM:
    case F_CHIME_TO:
        put2(0, cfg.chime_from, 0);
        put2(2, cfg.chime_to, 0);
        seg[2] |= DP;
        flash = field_id == F_CHIME_FROM ? 0x03 : 0x0C;
        break;
    case F_ALARMS:
        draw_choice(G_A, G_L, cfg.alarms);
        break;
    case F_DAILY:
        draw_on_off(cfg.daily);
        seg[1] |= DP;
        seg[3] = G_E;
        flash = 0x03;
        break;
    case F_AUTO:
        draw_on_off(cfg.auto_bright);
        seg[2] = DP;
        seg[3] = G_L;
        flash = 0x03;
        break;
    case F_BRIGHT:
        seg[1] = G_L;
        seg[2] = digits[cfg.bright] | DP;
        flash = cfg.auto_bright ? 0 : 0x04;
        break;
    case F_TEMP:
        draw_temp();
        flash = 0x07;
        break;
    case F_UNIT:
        seg[3] = (cfg.fahrenheit ? G_F : G_C) | DP;
        flash = 0x08;
        break;
    case F_COLOR:
        if (!sub) {
            draw_choice(G_D, G_C, cfg.color_mode);
        } else if (cfg.color_mode == 1) {
            draw_page(sub - 1);
            color_page = sub - 1;
            flash = 0x0F;
        } else {
            for (n = 0; n < 4; n++)
                seg[n] = digits[n + 1];
            flash = 1 << (sub - 1);
        }
        break;
    case F_TUNE:
        draw_choice(G_D, G_U, cfg.tune + 1);
        break;
    case F_VOICE:
        draw_on_off(!cfg.mute);
        seg[2] = DP;
        seg[3] = G_U;
        flash = 0x03;
        break;
    case F_CORR:
    case F_CORR_FINE:
        /* "-3:4d" = 3.4 s less per day, rounded; then "-3:42", exactly */
        c = cfg.time_corr;
        if (c < 0) {
            c = -c;
            seg[0] = G_DASH;
        }
        if (field_id == F_CORR) {
            c = (c + 5) / 10 * 10;
            flash = 0x07;
        } else {
            flash = 0x0C;
        }
        put2(2, (uint8_t)(c % 100), 1);
        seg[1] = digits[c / 100] | DP;
        if (field_id == F_CORR)
            seg[3] = G_D;
        break;
#ifdef TCOMP
    case F_T0:
        /* "26:5t" or "--  t" */
        if (cfg.t0) {
            c = T0_TENTHS(cfg.t0);
            put2(0, c / 10, 1);
            seg[1] |= DP;
            seg[2] = digits[c % 10];
        } else {
            draw_on_off(0);
        }
        seg[3] = G_T;
        flash = 0x07;
        break;
#endif
#ifdef DST
    case F_DST:                          /* "dS:EU", off: "dS:--" */
        seg[0] = G_D;
        seg[1] = G_S | DP;
        seg[2] = cfg.dst ? dst_rules[cfg.dst - 1][0] : G_DASH;
        seg[3] = cfg.dst ? dst_rules[cfg.dst - 1][1] : G_DASH;
        flash = 0x0C;
        break;
#endif
    case F_PAGES:
        draw_choice(G_D, G_P, cfg.pages);
        break;
    }
}

/* Next value in lo..hi, wrapping */
static uint8_t inc(uint8_t v, uint8_t lo, uint8_t hi)
{
    return v >= hi ? lo : v + 1;
}

static int8_t inc_signed(int8_t v, int8_t limit)
{
    return v >= limit ? -limit : v + 1;
}

void field_up(void)
{
    uint8_t n, part;
    int c;
    __xdata alarm_t *a;

    draw_flash_restart();
    if (field_id <= F_DAY) {
        rtc_read();                      /* the day must be current, also at midnight */
        if (field_id == F_YEAR)
            rtc.year = inc(rtc.year, 0, 99);
        else if (field_id == F_MONTH)
            rtc.month = inc(rtc.month, 1, 12);
        else
            rtc.day = inc(rtc.day, 1, days_in_month());
        if (rtc.day > days_in_month())
            rtc.day = days_in_month();
        rtc_write_date();
        dst_set();
        return;
    }
    if (field_id <= F_MIN) {
        rtc_read();
        if (field_id == F_HOUR)
            rtc.hour = inc(rtc.hour, 0, 23);
        else
            rtc.min = inc(rtc.min, 0, 59);
        rtc.sec = 0;
        clock_set_time();
        return;
    }
    if (field_id >= F_ALARM && field_id < F_DAILY) {
        n = field_id - F_ALARM;
        part = n % 3;
        a = &cfg.alarm[n / 3];
        if (part == 0)
            a->on = !a->on;
        else if (part == 1)
            a->hour = inc(a->hour, 0, 23);
        else
            a->min = inc(a->min, 0, 59);
        return;
    }

    switch (field_id) {
    case F_H24:        cfg.h24 = !cfg.h24; break;
    case F_CHIME_FROM: cfg.chime_from = inc(cfg.chime_from, 0, 23); break;
    case F_CHIME_TO:   cfg.chime_to = inc(cfg.chime_to, 0, 23); break;
    case F_ALARMS:     cfg.alarms = inc(cfg.alarms, 1, MAX_ALARMS); break;
    case F_DAILY:      cfg.daily = !cfg.daily; break;
    case F_AUTO:       cfg.auto_bright = !cfg.auto_bright; break;
    case F_BRIGHT:
        if (!cfg.auto_bright)
            cfg.bright = inc(cfg.bright, 1, 3);
        break;
    case F_TEMP:       cfg.temp_offset = inc_signed(cfg.temp_offset, 9); break;
    case F_UNIT:       cfg.fahrenheit = !cfg.fahrenheit; break;
    case F_COLOR:
        if (!sub) {
            cfg.color_mode = inc(cfg.color_mode, 1, 4);
            break;
        }
        n = cfg.color[sub - 1];
        if (cfg.color_mode == 1)
            cfg.color[sub - 1] = (n & 0x70) | inc(n & 7, 1, 7);
        else
            cfg.color[sub - 1] = (n & 7) | inc(n >> 4, 1, 7) << 4;
        break;
    case F_TUNE:
        cfg.tune = inc(cfg.tune, 0, ALARM_TUNES - 1);
        music_play(cfg.tune, 0);         /* preview */
        break;
    case F_VOICE:
        cfg.mute = !cfg.mute;
        voice_say(SAY_VOICE, SAY_NOTHING);       /* heard only when switched on */
        break;
    case F_CORR:
    case F_CORR_FINE:
        c = cfg.time_corr;
        do
            c++;
        while (field_id == F_CORR && c % 50);    /* on to the next half second */
        if (c > MAX_CORR)
            c = -MAX_CORR;
        cfg.time_corr = c;
        break;
#ifdef TCOMP
    case F_T0:                           /* off, 15.0, 15.5 .. 35.0 */
        cfg.t0 = !cfg.t0 ? 1 : cfg.t0 == T0_MAX ? 0 : (cfg.t0 - 1) / 5 * 5 + 6;
        break;
#endif
#ifdef DST
    case F_DST:
        cfg.dst = inc(cfg.dst, 0, DST_MAX);
        dst_set();
        break;
#endif
    case F_PAGES:      cfg.pages = inc(cfg.pages, 1, 4); break;
    }
}

