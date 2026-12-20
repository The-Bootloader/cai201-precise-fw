/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* TM1650 display of the single-colour clock: SCL = D0, SDA = D1. */
#ifndef TM1650_H
#define TM1650_H
#include <stdint.h>

uint8_t tm1650_detect(void);     /* also sets up the pins; 1 = present */
void tm1650_brightness(uint8_t level);               /* 1..3 */
void tm1650_update(void);        /* call every 10 ms: sends what changed in disp_seg */

#endif
