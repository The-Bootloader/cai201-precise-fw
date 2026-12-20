/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Debounced buttons. Masks are KEY_BIT_SET and KEY_BIT_UP from hal.h. */
#ifndef KEYS_H
#define KEYS_H
#include <stdint.h>

extern uint8_t keys_down;        /* buttons held now */
extern uint8_t keys_pressed;     /* set for one tick when the first button goes down */
extern uint8_t keys_released;    /* set for one tick when all are up again: every button used */

void keys_tick(void);            /* call every 10 ms */
uint8_t keys_held(uint8_t mask, uint16_t ticks);     /* 1 once, after exactly this time */
uint8_t keys_repeat(uint8_t mask);                   /* 1 at each auto-repeat */
void keys_consume(void);         /* ignore the buttons until all are released */

#endif
