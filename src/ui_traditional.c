/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* A bedside alarm clock's interface. docs/UI.md
   Tap SET: date, weekday, temperature.  Hold SET: set the clock.
   Tap UP: alarm, and again to switch it.  Hold UP: set the alarm.
   Tap both: options.  While ringing: UP = snooze, SET = off. */
#include "hal.h"
#include "ds1302.h"
#include "keys.h"
#include "draw.h"
#include "fields.h"
#include "settings.h"
#include "clock.h"
#include "voice.h"
#include "ui.h"

#define BOTH           (KEY_BIT_SET | KEY_BIT_UP)
#define HOLD           150       /* 1.5 s */
#define VIEW_TIME      40        /* in 100 ms */
#define LABEL_TIME     8         /* "A- 2" before its time, when there are several alarms */
#define EDIT_TIMEOUT   150

const __code uint8_t ui_default_pages = 1;           /* just the time */

enum { HOME, PEEK, ALARM, CANCELLED, EDIT_CLOCK, EDIT_ALARM, EDIT_OPTIONS };

static __idata uint8_t mode;
static __idata uint8_t timer;                    /* 100 ms steps spent in this mode since the last key */
static __idata uint8_t page;                     /* PEEK */
static __idata uint8_t alarm;                    /* ALARM, EDIT_ALARM */

static void go(uint8_t m)
{
    mode = m;
    timer = 0;
}

static void edit(uint8_t m, uint8_t field, uint8_t title)
{
    (void)title;                         /* unused without VOICE */
    go(m);
    field_select(field);
    voice_say(title, field_prompt());
    keys_consume();
}

static void show_alarm(uint8_t n)
{
    alarm = n;
    go(ALARM);
}

void ui_init(void)
{
    field_select(F_YEAR);                /* stops a melody preview */
    pages_restart();
    go(HOME);
}

static void finish(void)
{
    settings_save();
    if (mode == EDIT_ALARM)
        show_alarm(alarm);               /* confirm what was set */
    else
        ui_init();
    voice_say(SAY_SAVED, SAY_NOTHING);
    keys_consume();
}

static void edit_next(void)
{
    uint8_t last = field_id;

    if (mode == EDIT_ALARM) {
        if (last == F_ALARM_MIN(alarm))
            finish();
        else
            field_select(F_ALARM_MIN(alarm));
    } else if (mode == EDIT_CLOCK) {     /* hour, minute, year, month, day */
        if (last == F_DAY)
            finish();
        else
            field_select(last == F_MIN ? F_YEAR : last + 1);
    } else {
        field_next();
        if (field_id == F_ALARM)         /* alarms are set with UP, not here */
            field_select(F_DAILY);
        if (field_id == F_END)
            finish();
    }
}

static void edit_keys(void)
{
    if (keys_down)
        timer = 0;
    if (keys_held(KEY_BIT_SET, HOLD)) {
        finish();
    } else if (keys_released == KEY_BIT_SET) {       /* not on the press: holding means "done" */
        edit_next();
        if (mode >= EDIT_CLOCK && field_prompt() != SAY_NOTHING)
            voice_say(field_prompt(), SAY_NOTHING);
    } else if (keys_pressed == KEY_BIT_UP || keys_repeat(KEY_BIT_UP)) {
        field_up();
    }
}

static void view_keys(void)
{
    if (keys_held(KEY_BIT_SET, HOLD)) {
        edit(EDIT_CLOCK, F_HOUR, SAY_SET_CLOCK);
    } else if (keys_held(KEY_BIT_UP, HOLD)) {
        if (mode != ALARM)
            alarm = 0;
        cfg.alarm[alarm].on = 1;         /* setting an alarm switches it on */
        edit(EDIT_ALARM, F_ALARM_HOUR(alarm), SAY_SET_ALARM);
    } else if (keys_released == BOTH) {
        edit(EDIT_OPTIONS, F_H24, SAY_OPTIONS);
    } else if (keys_released == KEY_BIT_UP) {
        if (mode == ALARM) {
            cfg.alarm[alarm].on = !cfg.alarm[alarm].on;
            settings_save();
            voice_say(cfg.alarm[alarm].on ? SAY_ALARM_ON : SAY_ALARM_OFF, SAY_NOTHING);
            timer = LABEL_TIME;          /* show the new state at once */
        } else {
            show_alarm(0);
        }
    } else if (keys_released == KEY_BIT_SET) {
        if (alarm_snoozing()) {
            alarm_stop();
            go(CANCELLED);
        } else if (mode == ALARM) {
            if (alarm + 1 < cfg.alarms)
                show_alarm(alarm + 1);
            else
                ui_init();
        } else if (mode == PEEK && page == PAGE_TEMP) {
            ui_init();
        } else {
            page = mode != PEEK ? PAGE_DATE : page == PAGE_DATE ? PAGE_WEEK : PAGE_TEMP;
            go(PEEK);
        }
    }
}

void ui_keys(void)
{
    if (keys_pressed && alarm_ringing()) {
        if (keys_pressed == KEY_BIT_UP)
            alarm_snooze();
        else
            alarm_stop();
        ui_init();
        if (alarm_snoozing())
            voice_say(SAY_SNOOZE, SAY_NOTHING);
        keys_consume();
    } else if (mode >= EDIT_CLOCK) {
        edit_keys();
    } else {
        view_keys();
    }
}

void ui_tick(void)
{
    if (mode == HOME) {
        pages_tick();
        return;
    }
    timer++;
    if (mode >= EDIT_CLOCK) {
        if (timer >= EDIT_TIMEOUT)
            finish();
    } else if (timer >= VIEW_TIME) {
        ui_init();
    }
}

static void draw_off(void)
{
    seg[0] = G_O;
    seg[1] = G_F;
    seg[2] = G_F;
}

void ui_draw(void)
{
    if (mode == HOME) {
        if (alarm_snoozing())
            draw_time(rtc.hour, rtc.min, 1);         /* steady colon */
        else
            pages_draw();
    } else if (mode == PEEK) {
        draw_page(page);
        color_page = page;
    } else if (mode == CANCELLED) {
        draw_off();
    } else if (mode == ALARM) {
        if (cfg.alarms > 1 && timer < LABEL_TIME) {
            seg[0] = G_A;
            seg[1] = digits[alarm + 1];
        } else if (cfg.alarm[alarm].on) {
            draw_time(cfg.alarm[alarm].hour, cfg.alarm[alarm].min, 1);
        } else {
            draw_off();
        }
    } else {
        field_draw();
    }
}

uint8_t ui_editing(void)
{
    return mode >= EDIT_CLOCK;
}
