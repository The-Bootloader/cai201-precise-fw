/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "hal.h"
#include "keys.h"

#define DEBOUNCE       3
#define REPEAT_DELAY   60
#define REPEAT_PERIOD  15

uint8_t keys_down, keys_pressed, keys_released;
static __idata uint8_t raw, stable, used, consumed;
static __idata uint16_t ticks;           /* since keys_down last changed */

void keys_tick(void)
{
    uint8_t now = hal_keys();

    keys_pressed = 0;
    keys_released = 0;
    if (now != raw) {
        raw = now;
        stable = 0;
    } else if (stable < DEBOUNCE) {
        stable++;
    }
    if (stable < DEBOUNCE || now == keys_down) {
        if (ticks < 0xFFFF)
            ticks++;
        return;
    }

    if (!now) {
        if (!consumed)
            keys_released = used;
        used = 0;
        consumed = 0;
    } else if (!keys_down) {
        keys_pressed = now;
    }
    used |= now;
    keys_down = now;
    ticks = 0;
}

uint8_t keys_held(uint8_t mask, uint16_t t)
{
    return !consumed && keys_down == mask && ticks == t;
}

uint8_t keys_repeat(uint8_t mask)
{
    return !consumed && keys_down == mask && ticks >= REPEAT_DELAY && ticks % REPEAT_PERIOD == 0;
}

void keys_consume(void)
{
    consumed = keys_down != 0;
}
