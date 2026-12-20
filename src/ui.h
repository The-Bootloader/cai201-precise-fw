/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* The user interface layer. Exactly one ui_*.c file is linked: make UI=traditional|classic.
   To add another, implement these functions in src/ui_<name>.c. It can use keys.h for input,
   draw.h for output, fields.h to change settings, and clock.h for the alarm. Reset with
   SET+UP (3 s) is handled in app.c for every user interface. */
#ifndef UI_H
#define UI_H
#include <stdint.h>

extern const __code uint8_t ui_default_pages;        /* dP setting after a reset */

void ui_init(void);              /* at start and after a reset */
void ui_keys(void);              /* every 10 ms, after keys_tick */
void ui_tick(void);              /* every 100 ms */
void ui_draw(void);              /* between draw_begin and draw_end */
uint8_t ui_editing(void);        /* 1 = hold back alarms and the hourly report */

#endif
