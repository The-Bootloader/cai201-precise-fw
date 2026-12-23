/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>
#include "board.h"
#include "hal.h"
#include "ds1302.h"
#include "music.h"
#include "settings.h"
#include "light.h"
#include "dst.h"
#include "clock.h"

#define RING_TIME      600       /* in 100 ms */
#define SNOOZE_MINUTES 9

/* Local variables outside the direct RAM, which is full with TCOMP (the others lack flash instead) */
#ifdef TCOMP
#define NOT_DIRECT static __idata
#else
#define NOT_DIRECT
#endif

static __idata uint16_t ring_left;
#ifdef REPORT
__xdata int32_t clock_corrected;
#endif
__idata uint8_t clock_snooze;              /* minutes */
static __xdata alarm_t *__idata rang;      /* the alarm that rang last, so the one snoozing */
static __idata uint8_t rang_n;             /* and its number, 0.. */
static __idata uint8_t last_min, corr_done, corr_held;
#ifdef TCOMP
/* Whole hours since the time was set (page, buttons), up to 24. 24 at power-on and after each correction:
   the next correction is then for a whole day. Under 24, the clock drifted for only that part of a day. */
static __idata uint8_t set_hours, set_minutes;
#endif
__idata uint8_t clock_phase;                    /* 10 ms steps since the second changed */
__idata uint8_t clock_level;
__idata uint16_t clock_temp, clock_light;     /* smoothed ADC readings x 16 */

void clock_set_time(void)
{
    rtc_write();
    clock_phase = 0;
    last_min = rtc.min;
    corr_done = 0;
    dst_set();
#ifdef TCOMP
    set_hours = set_minutes = 0;
#endif
}

void clock_factory_time(void)
{
    static const __code uint8_t factory[6] = { 50, 59, 7, 1, 1, 19 };    /* 2019-01-01 07:59:50 */

    memcpy(&rtc, factory, sizeof factory);
    clock_set_time();
}

/* ---- Sensors ---- */
/* ADC reading of the 10K/B3950 divider at -40, -35 .. 85 C */
static const __code uint16_t ntc[26] = {
    998, 988, 974, 957, 934, 907, 873, 834, 788, 738, 684, 627, 569,
    512, 456, 403, 354, 310, 270, 235, 204, 177, 153, 133, 115, 100
};

/* Uncorrected, in tenths of a degree C */
static int sensor_temperature(void)
{
    const __code uint16_t *t = ntc;
    uint16_t a = clock_temp, hi, lo;
    int base = -400;

    if (a > 998 * 16)                    /* ntc[0], ntc[25] */
        a = 998 * 16;
    if (a < 100 * 16)
        a = 100 * 16;
    for (;;) {                           /* the 5 C step with ntc[n] >= a > ntc[n + 1], the last one at most */
        hi = t[0] << 4;
        lo = t[1] << 4;
        if (a >= lo || t == ntc + 24)
            break;
        t++;
        base += 50;
    }
    return base + (int)((uint32_t)(hi - a) * 50 / (hi - lo));
}

/* Corrected temperature in the selected unit, rounded */
int clock_temperature(void)
{
    int t = sensor_temperature() + cfg.temp_offset * 10;

    if (cfg.fahrenheit)
        t = (int)((long)t * 9 / 5) + 320;
    return (t >= 0 ? t + 5 : t - 5) / 10;
}

static void sample(void)
{
    clock_temp += hal_adc(ADC_CH_TEMP) - (clock_temp >> 4);
    if (!light_flashing())
        clock_light += hal_adc(ADC_CH_LIGHT) - (clock_light >> 4);
}

static void update_brightness(void)
{
    uint16_t light = clock_light >> 4;

    /* A level changes only when the reading is clearly past the threshold. */
    if (clock_level == 3) {
        if (light > LIGHT_MID + LIGHT_HYST)
            clock_level = 2;
    } else if (clock_level == 2) {
        if (light > LIGHT_DARK + LIGHT_HYST)
            clock_level = 1;
        else if (light < LIGHT_MID - LIGHT_HYST)
            clock_level = 3;
    } else if (light < LIGHT_DARK - LIGHT_HYST) {
        clock_level = 2;
    }
    hal_brightness(cfg.auto_bright ? clock_level : cfg.bright);
}

/* ---- Alarms ---- */
uint8_t alarm_ringing(void)
{
    return ring_left != 0;
}

uint8_t alarm_snoozing(void)
{
    return clock_snooze != 0;
}

void alarm_stop(void)
{
    ring_left = 0;
    clock_snooze = 0;
    music_stop();
}

void alarm_snooze(void)
{
    alarm_stop();
    clock_snooze = SNOOZE_MINUTES;
}

static void ring(void)
{
    clock_snooze = 0;
    ring_left = RING_TIME;
    music_play(cfg.tune, 1);
}

static uint8_t chime_due(void)
{
    uint8_t h = rtc.hour, from = cfg.chime_from, to = cfg.chime_to;

    if (rtc.min || from == to)
        return 0;
    if (from < to)
        return h >= from && h <= to;
    return h >= from || h <= to;
}

static uint8_t alarm_due(void)
{
    uint8_t i;

    if (!cfg.daily && rtc.wday > 5)
        return 0;
    for (i = 0; i < cfg.alarms; i++)
        if (cfg.alarm[i].on && cfg.alarm[i].hour == rtc.hour && cfg.alarm[i].min == rtc.min) {
            rang = &cfg.alarm[i];
            rang_n = i;
            return 1;
        }
    return 0;
}

static void minute_events(void)
{
    uint8_t snooze_over = 0;

    if (clock_snooze && !--clock_snooze)
        snooze_over = 1;
    if (snooze_over || alarm_due())
        ring();
    else if (chime_due() && !ring_left)
        music_play(TUNE_CHIME, 0);
}

/* ---- Accuracy ---- */
#ifdef TCOMP
/* A watch crystal runs slower by 0.034 ppm x (T - T0)^2 = 0.00294 s per day x (T - T0)^2. The daily
   correction makes up for that too, from the average of (T - T0)^2 since the last one. So time_corr
   is the correction at T0. T is the sensor's reading, without the user's temperature setting. */
__xdata int16_t clock_comp;
static __xdata uint32_t comp_sum;
static __xdata uint16_t comp_count;
static __xdata uint8_t comp_t0;

static void compensate(void)             /* every minute */
{
    NOT_DIRECT int d;

    if (cfg.t0 != comp_t0) {
        comp_t0 = cfg.t0;
        comp_count = 0;
    }
    if (!comp_count)
        comp_sum = 0;
    clock_comp = 0;
    if (!cfg.t0)
        return;
    d = sensor_temperature() - T0_TENTHS(cfg.t0);
    if (d < 0)
        d = -d;
    comp_sum += (uint32_t)(uint16_t)d * (uint16_t)d;
    comp_count++;
    clock_comp = (comp_sum / comp_count * 385 + 65536) >> 17;        /* x 0.00294, in 0.01 s */
}
#endif

/* Daily correction at 05:00:30: an hour that daylight saving never skips or repeats, and far enough from the
   minute ends for +-9 s and the temperature. Only whole seconds can be written, and that restarts the clock
   chip's second (rtc_write_seconds). So it waits, from the moment second 30 begins, until the one from which the
   correction leads to a whole second, in 10 ms ticks.
   The ticks only tell when a second begins to within 10 ms. So in the last tick of second 29 it watches the chip
   closely (under 12 ms) and notes the tick count and the ms in it at which second 30 began; when that many ticks
   more have passed, it waits for that ms (under 10 ms). It counts the ticks as the interrupt counts them: a late
   step of the main loop (the status report is made at second 30) must not make it early. The correction is then
   right to about 1 ms, and the main loop is never held up for long.
   Builds without TCOMP lack the flash for that: theirs is on average 5 ms too little. */
#ifdef TCOMP
static __idata uint8_t corr_tick, corr_ms;     /* when second 30 began */

static void correct_time(void)
{
    NOT_DIRECT int total;
    int c;
    uint8_t wait = 0, n, m, t;

    if (rtc.hour != 5 || rtc.min != 0) {
        corr_done = 0;
        return;
    }
    if (corr_done)
        return;
    if (rtc.sec == 29 && clock_phase >= 99) {
        n = 15;
        hal_ms(&m);
        while (rtc_read(), rtc.sec == 29)
            if (hal_ms(&t), t != m) {
                m = t;
                if (!--n)
                    return;              /* not yet: the ticks will see it, to within 10 ms */
            }
        clock_phase = 0;
        corr_tick = hal_ms(&corr_ms);
    } else if (rtc.sec == 30 && !clock_phase) {
        corr_tick = hal_ms(&corr_ms);    /* seen by the ticks only */
    }
    total = cfg.time_corr + clock_comp;
    /* The time set less than a day ago: it drifted only since then */
    if (set_hours < 24) {
        c = ((unsigned)(total < 0 ? -total : total) * set_hours + 12) / 24;
        total = total < 0 ? -c : c;
    }
    c = total;
    while (c % 100) {
        c++;
        wait++;
    }
    if (rtc.sec == 30) {
        if ((uint8_t)(hal_ms(&m) - corr_tick) < wait)
            return;
        while ((uint8_t)(hal_ms(&m) - corr_tick) == wait && m < corr_ms)
            ;
    } else if (rtc.sec != 31 || clock_phase) {
        return;                          /* 31: the moment was missed, by up to 10 ms */
    }
    corr_done = 1;
    comp_count = 0;                      /* a new day */
    set_hours = 24;                      /* the next ones are for a whole day */
    if (total) {
        rtc_write_seconds(rtc.sec = 30 + c / 100);
        clock_phase = 0;
#ifdef REPORT
        clock_corrected += total;
#endif
    }
}
#else
static void correct_time(void)
{
    int total, c;
    uint8_t wait = 0;

    if (rtc.hour != 5 || rtc.min != 0) {
        corr_done = 0;
        return;
    }
    if (corr_done)
        return;
    c = total = cfg.time_corr;
    while (c % 100) {
        c++;
        wait++;
    }
    /* A wait of 99 may just miss: then it is done when the next second begins. */
    if (rtc.sec == 30 ? clock_phase < wait : rtc.sec != 31 || clock_phase)
        return;
    corr_done = 1;
    if (total) {
        rtc_write_seconds(30 + c / 100);
        clock_phase = 0;
#ifdef REPORT
        clock_corrected += total;
#endif
    }
}
#endif

void clock_read(void)
{
    uint8_t s = rtc.sec;

    rtc_read();
    if (rtc.sec != s)
        clock_phase = 0;
    else if (clock_phase < 100)
        clock_phase++;
    if (!corr_held)
        correct_time();
}

void clock_init(void)
{
    if (!rtc_read()) {
        clock_factory_time();
        settings_save();
    }
    dst_check();                         /* it may have become due without power */
    last_min = rtc.min;
#ifdef TCOMP
    set_hours = 24;                      /* not known: as before */
#endif
    clock_temp = hal_adc(ADC_CH_TEMP) << 4;
    clock_light = hal_adc(ADC_CH_LIGHT) << 4;
    clock_level = 3;
}

void clock_tick(uint8_t events)
{
    corr_held = !events;
    sample();
    update_brightness();
    if (ring_left && !--ring_left)
        music_stop();
    /* Switching off the snoozing alarm (buttons, menu, page, fewer alarms) also cancels its snooze */
    if (!rang->on || rang_n >= cfg.alarms)
        clock_snooze = 0;
    if (rtc.min != last_min) {
#ifdef TCOMP
        compensate();
        if (set_hours < 24 && ++set_minutes == 60) {
            set_minutes = 0;
            set_hours++;
        }
#endif
        if (events) {
            dst_check();                 /* first: alarms go by the new time */
            minute_events();
        }
    }
    last_min = rtc.min;                  /* setting the time must not trigger an alarm */
}
