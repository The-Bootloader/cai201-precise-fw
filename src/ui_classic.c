/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* The kit manual's interface: one menu with every setting. docs/SPEC.md */
#include "hal.h"
#include "keys.h"
#include "draw.h"
#include "fields.h"
#include "settings.h"
#include "clock.h"
#include "ui.h"

#define HOLD           300       /* 3 s */
#define MENU_TIMEOUT   150       /* in 100 ms */

const __code uint8_t ui_default_pages = 4;

static uint8_t in_menu, idle;

static void leave(void)
{
    settings_save();
    ui_init();
}

static void enter(uint8_t field)
{
    in_menu = 1;
    idle = 0;
    field_select(field);
    keys_consume();
}

void ui_init(void)
{
    field_select(F_YEAR);
    in_menu = 0;
    pages_restart();
}

void ui_keys(void)
{
    if (keys_pressed && alarm_ringing()) {
        alarm_stop();
        keys_consume();                  /* this press only silences the alarm */
        return;
    }
    if (!in_menu) {
        if (keys_held(KEY_BIT_SET, HOLD))
            enter(F_YEAR);
        else if (keys_held(KEY_BIT_UP, HOLD))
            enter(F_H24);
        return;
    }
    if (keys_down)
        idle = 0;
    if (keys_pressed == KEY_BIT_SET) {
        field_next();
        if (field_id == F_END)
            leave();
    } else if (keys_pressed == KEY_BIT_UP || keys_repeat(KEY_BIT_UP)) {
        field_up();
    }
}

void ui_tick(void)
{
    if (!in_menu)
        pages_tick();
    else if (++idle >= MENU_TIMEOUT)
        leave();
}

void ui_draw(void)
{
    if (in_menu)
        field_draw();
    else
        pages_draw();
}

uint8_t ui_editing(void)
{
    return in_menu;
}
