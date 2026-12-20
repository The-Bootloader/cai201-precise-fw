/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Connects the modules. Everything the user sees is in the ui_*.c file chosen at build time. */
#include "hal.h"
#include "ds1302.h"
#include "music.h"
#include "settings.h"
#include "keys.h"
#include "clock.h"
#include "draw.h"
#include "light.h"
#include "remote.h"
#include "report.h"
#include "ui.h"
#include "app.h"

#define RESET_HOLD 300           /* 3 s */

#define NOTE_TIME  15            /* 1.5 s, in 100 ms */

static uint8_t tick10, resetting;
static __idata uint8_t note;             /* LIGHT_...: what to show instead of the clock */
static __idata uint8_t note_left;

/* Hold SET+UP: everything lights and the buzzer sounds. The reset happens on release. */
static void check_reset(void)
{
    if (resetting) {
        if (!keys_down) {
            resetting = 0;
            hal_tone(0);
            settings_reset();
            clock_factory_time();
            ui_init();
        }
    } else if (keys_held(KEY_BIT_SET | KEY_BIT_UP, RESET_HOLD)) {
        resetting = 1;
        keys_consume();
        alarm_stop();
        hal_tone(2000);
    }
}

#ifdef LIGHT
/* Time and settings sent by web/clock.html. The result shows for a moment; a key ends it. */
static void check_light(void)
{
    uint8_t state;

    if (resetting || keys_down || ui_editing() || alarm_ringing()) {
        light_restart();
        note = LIGHT_IDLE;
        return;
    }
    state = light_tick();
    if (state == LIGHT_DONE) {
        if (remote_apply()) {
            ui_init();
            music_play(TUNE_CHIME, 0);
        } else {
            state = LIGHT_FAILED;
        }
    }
    if (state != LIGHT_IDLE) {
        note = state;
        note_left = NOTE_TIME;
    }
}

static void draw_note(void)
{
    if (note == LIGHT_DONE) {
        seg[0] = G_D;
        seg[1] = G_O;
        seg[2] = G_N;
        seg[3] = G_E;
    } else {
        seg[1] = note == LIGHT_FAILED ? G_E : G_R;   /* "Err" or "rEC" */
        seg[2] = note == LIGHT_FAILED ? G_R : G_E;
        seg[3] = note == LIGHT_FAILED ? G_R : G_C;
    }
}
#else
#define check_light() ((void)0)
#define draw_note() ((void)0)
#define light_restart() ((void)0)
#endif

void app_init(void)
{
    rtc_init();
    settings_load();
    clock_init();
    light_restart();
    ui_init();
}

void app_tick(void)
{
    clock_read();                        /* first, for even timing */
    check_light();
    music_tick();
    keys_tick();
    draw_tick();
    check_reset();
    if (!resetting)
        ui_keys();

    if (++tick10 == 10) {
        tick10 = 0;
        clock_tick(!resetting && !ui_editing());
        if (!resetting)
            ui_tick();
        if (note && !--note_left)
            note = LIGHT_IDLE;
    }
    if (tick10 % 5 == 0) {
        if (resetting) {
            draw_all_lit();
        } else {
            draw_begin();
            if (note)
                draw_note();
            else
                ui_draw();
            draw_end();
        }
    }
    report_tick();
}
