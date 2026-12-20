/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "board.h"
#include "hal.h"
#include "ds1302.h"
#include "settings.h"
#include "clock.h"
#include "light.h"
#include "report.h"

#define PERIOD 1000              /* 10 s, in 10 ms */

/* Timing (docs/SERIAL.md): a report starts with one character, the mark, and the time line then
   says at what time of the clock that was sent. Whatever delays the mark changes that time too,
   and delays after it do not matter. */
static __xdata uint8_t mark;             /* 1 = the mark is due */
static __xdata rtc_t at;                 /* when it was sent ... */
static __xdata int32_t at_done;          /* clock_corrected then */
static __xdata uint16_t at_ms;           /* ... and the ms since that second began */

/* One line at a time: the next is made when the last has been sent. */
static __xdata char buf[120];
static __xdata uint8_t len, pos;
static __xdata uint8_t line;             /* next line to make; 0 = report finished */
static __xdata uint16_t timer = PERIOD - 100;        /* the first report after 1 s */
static __xdata uint8_t up_tick, up_sec, up_min;
static __xdata uint16_t up_hour;

static void ch(char c)
{
    if (len < sizeof buf)
        buf[len++] = c;
}

static void text(const __code char *s)
{
    while (*s)
        ch(*s++);
}

static void number(uint16_t v)
{
    uint16_t div = 10000;

    while (div > 1 && v < div)
        div /= 10;
    for (; div; div /= 10)
        ch('0' + v / div % 10);
}

static void two(uint8_t v)
{
    ch('0' + v / 10);
    ch('0' + v % 10);
}

static void sign(int v)
{
    ch(v < 0 ? '-' : '+');
}

/* v in hundredths */
static void hundredths(int32_t v)
{
    static __xdata uint32_t u;           /* direct RAM is full */

    u = v < 0 ? -v : v;
    ch(v < 0 ? '-' : '+');
    number(u / 100);
    ch('.');
    two(u % 100);
}

static void time(uint8_t h, uint8_t m)
{
    two(h);
    ch(':');
    two(m);
}

static void on_off(uint8_t on)
{
    text(on ? "on" : "off");
}

static void line_time(void)
{
    static const __code char days[] = "MonTueWedThuFriSatSun";
    uint8_t i;

    text("\ntime 20");
    two(at.year);
    ch('-');
    two(at.month);
    ch('-');
    two(at.day);
    ch(' ');
    for (i = 0; i < 3; i++)
        ch(days[(at.wday - 1) * 3 + i]);
    ch(' ');
    time(at.hour, at.min);
    ch(':');
    two(at.sec);
    ch('.');
    if (at_ms > 999)
        at_ms = 999;
    ch('0' + at_ms / 100);
    two(at_ms % 100);
    text(", up ");
    number(up_hour);
    ch(':');
    time(up_min, up_sec);
}

static void line_drift(void)
{
    text("corr ");
    hundredths(cfg.time_corr);
    text(" s/d, ");
    if (cfg.t0) {
        text("T0 ");
        number(T0_TENTHS(cfg.t0) / 10);
        ch('.');
        ch('0' + T0_TENTHS(cfg.t0) % 10);
        text(" C ");
        hundredths(clock_comp);
        text(" s/d, ");
    }
    text("done ");
    hundredths(at_done);
    text(" s");
}

static void line_sensors(void)
{
    uint16_t v;
    int t;

    text("adc temp ");
    number(hal_adc(ADC_CH_TEMP));
    text(" avg ");
    number(clock_temp >> 4);
    text(" = ");
    t = clock_temperature();
    sign(t);
    number(t < 0 ? -t : t);
    text(cfg.fahrenheit ? " F" : " C");
    text(", light ");
    number(hal_adc(ADC_CH_LIGHT));
    text(" avg ");
    number(clock_light >> 4);
    text(" lvl ");
    number(clock_level);
    text(", vcc ");
    v = hal_adc(ADC_CH_REF);
    number(v ? (uint16_t)(1190UL * 1023 / v) : 0);
    text(" mV");
}

static void line_receiver(void)
{
    text("rx ");
    if (light_low > light_high) {        /* alarm ringing or menu open */
        text("off");
    } else {
        text("light ");
        number(light_low >> 2);
        text("-");
        number(light_high >> 2);
    }
    light_low = 0xFFFF;
    light_high = 0;
    text(", unit ");
    number((uint16_t)light_preamble * 10 / 12);
    text(" ms, ok ");
    number(light_good);
    text(", err ");
    number(light_bad);
}

static void line_alarms(void)
{
    uint8_t i;

    text("alarm ");
    text(cfg.daily ? "daily" : "Mon-Fri");
    for (i = 0; i < cfg.alarms; i++) {
        text(", ");
        time(cfg.alarm[i].hour, cfg.alarm[i].min);
        ch(' ');
        on_off(cfg.alarm[i].on);
    }
    text(", tune ");
    number(cfg.tune + 1);
    if (alarm_ringing())
        text(", ring");
    if (clock_snooze) {
        text(", snooze ");
        number(clock_snooze);
        text(" m");
    }
}

static void line_options(void)
{
    text("opt ");
    text(cfg.h24 ? "24" : "12");
    text(" h, pg ");
    number(cfg.pages);
    text(", bn ");
    if (cfg.auto_bright)
        text("auto");
    else
        number(cfg.bright);
    text(", chime ");
    if (cfg.chime_from == cfg.chime_to) {
        on_off(0);
    } else {
        number(cfg.chime_from);
        ch('-');
        number(cfg.chime_to);
    }
    text(", temp ofs ");
    sign(cfg.temp_offset);
    number(cfg.temp_offset < 0 ? -cfg.temp_offset : cfg.temp_offset);
    text(" C, col ");
    number(cfg.color_mode);
    text(", dst ");
    number(cfg.dst);
    if (cfg.dst_on)
        text(" on");
}

static void make_line(void)
{
    len = 0;
    pos = 0;
    switch (line) {
    case 1: line_time(); break;
    case 2: line_drift(); break;
    case 3: line_sensors(); break;
    case 4: line_receiver(); break;
    case 5: line_alarms(); break;
    default: line_options(); break;
    }
    ch('\r');
    ch('\n');
    if (++line == 7)
        line = 0;
}

void report_tick(void)
{
    if (++up_tick == 100) {
        up_tick = 0;
        if (++up_sec == 60) {
            up_sec = 0;
            if (++up_min == 60) {
                up_min = 0;
                up_hour++;
            }
        }
    }
    if (++timer == PERIOD) {
        timer = 0;
        mark = hal_tm1650;
    }
    if (line && pos == len)
        make_line();
}

void report_send(void)
{
    uint8_t ms;

    if (pos == len && (line || !mark))
        return;
    ms = hal_serial_ready();
    if (!ms)
        return;
    if (pos != len) {
        hal_serial_send(buf[pos++]);
        return;
    }
    hal_serial_send('\r');
    mark = 0;
    at = rtc;                            /* as read at the last tick */
    at_ms = clock_phase * 10 + ms;
    at_done = clock_corrected;
    line = 1;
}
