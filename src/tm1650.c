/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "board.h"
#include "hal.h"
#include "tm1650.h"

#define SCL DISP_D0
#define SDA DISP_D1

#define CMD_CONTROL 0x48
#define CMD_DIGIT   0x68         /* +2 per digit */
#define REFRESH     100          /* resend everything every second, in case of a glitch */

static __idata uint8_t shown[4];
static __idata uint8_t control = TM1650_HIGH, control_shown;
static __idata uint8_t refresh;

static void delay_5us(void)
{
    uint8_t i = 28;

    while (--i)
        ;
}

/* Returns 1 if the display acknowledged. */
static uint8_t send(uint8_t v)
{
    uint8_t i;

    for (i = 8; i; i--) {
        SDA = v >> 7;
        v <<= 1;
        delay_5us();
        SCL = 1;
        delay_5us();
        SCL = 0;
    }
    SDA = 1;                     /* release for the acknowledge */
    delay_5us();
    SCL = 1;
    delay_5us();
    i = !SDA;
    SCL = 0;
    delay_5us();
    return i;
}

static uint8_t write(uint8_t cmd, uint8_t v)
{
    uint8_t ack;

    SDA = 0;                     /* start */
    delay_5us();
    SCL = 0;
    delay_5us();
    ack = send(cmd);
    ack &= send(v);
    SDA = 0;                     /* stop */
    delay_5us();
    SCL = 1;
    delay_5us();
    SDA = 1;
    delay_5us();
    return ack;
}

uint8_t tm1650_detect(void)
{
    uint8_t i;
    uint16_t w;

    /* Pins that can be pulled low by the display, with pull-ups */
    P5M1 = 0;
    P5M0 = 0;
    SCL = 1;
    SDA = 1;
#ifdef MCU_STC8G
    P_SW2 |= 0x80;
    P5PU = 0x30;                 /* internal 4K, stronger than the port's own */
    P_SW2 &= 0x7F;
#endif
    for (i = 0; i < 30; i++) {   /* allow about 0.3 s for the display to power up */
        for (w = 0; w < 2000; w++)
            delay_5us();
        if (write(CMD_CONTROL, TM1650_OFF))
            return 1;
    }
#ifdef MCU_STC8G
    P_SW2 |= 0x80;
    P5PU = 0;
    P_SW2 &= 0x7F;
#endif
    return 0;
}

void tm1650_brightness(uint8_t level)
{
    control = level == 1 ? TM1650_LOW : level == 2 ? TM1650_MID : TM1650_HIGH;
}

void tm1650_update(void)
{
    uint8_t i, s, all = 0;

    if (!refresh) {
        refresh = REFRESH;
        all = 1;
    }
    refresh--;
    for (i = 0; i < 4; i++) {
        s = disp_seg[i];
        if (all || s != shown[i]) {
            write(CMD_DIGIT + 2 * i, s);
            shown[i] = s;
        }
    }
    if (all || control != control_shown) {   /* last: digits are valid before it lights */
        write(CMD_CONTROL, control);
        control_shown = control;
    }
}
