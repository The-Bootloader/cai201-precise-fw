/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "board.h"
#include "hal.h"
#include "light.h"

/* The data is in the time from one dark-to-bright edge to the next. A light sensor is slow, above
   all when it gets dark, but the delay is nearly the same for every edge and so cancels out.
   Intervals, in units U of the sender's choice:
     preamble 3 3 3 3 ... , start 8, then 2 to 5 for two bits, most significant first.
   Frame: length (low 5 bits, whole frame without check value) | VERSION, data, CRC-16. */
#define VERSION   0x80
#define TIMEOUT   120            /* 1.2 s without an edge */

/* Readings are sums of 4: 0 = bright .. 4092 = dark. A change counts when it exceeds this. */
#define STEP(v)   (((v) >> 5) + 28)

__xdata uint8_t light_frame[LIGHT_MAX];
__idata uint8_t light_length;

static __idata uint16_t extreme;         /* darkest or brightest reading since the last change */
static __idata uint8_t bright;
static __idata uint8_t age;              /* since the last edge, in ticks */
static __idata uint8_t last[4];          /* preamble: the latest intervals */
__idata uint8_t light_preamble;               /* their sum = 12 U; 0 = no preamble yet */
static __idata uint8_t started;          /* the start interval has been seen */
static __idata uint8_t count, bits, byte;
static __idata uint16_t crc;
#ifdef REPORT
__xdata uint16_t light_low = 0xFFFF, light_high;
__xdata uint8_t light_good, light_bad;
#endif

void light_restart(void)
{
    uint8_t i;

    for (i = 0; i < 4; i++)
        last[i] = 0;
    light_preamble = 0;
    started = 0;
    count = 0;
}

uint8_t light_flashing(void)
{
    return light_preamble != 0;
}

/* CRC-16/CCITT. The result over a frame and its check value is 0. */
static void add_to_crc(uint8_t v)
{
    uint8_t i;

    crc ^= (uint16_t)v << 8;
    for (i = 8; i; i--)
        crc = crc & 0x8000 ? crc << 1 ^ 0x1021 : crc << 1;
}

static uint8_t fail(void)
{
    uint8_t was_receiving = count;

    light_restart();
#ifdef REPORT
    if (was_receiving)
        light_bad++;
#endif
    return was_receiving ? LIGHT_FAILED : LIGHT_IDLE;
}

/* Waits for 4 equal intervals followed by the start interval. */
static void preamble(uint8_t t)
{
    uint8_t i, d;
    uint16_t s;

    if (light_preamble && (uint16_t)t * 24 > (uint16_t)light_preamble * 13 && (uint16_t)t * 24 < (uint16_t)light_preamble * 19) {
        started = 1;
        bits = 0;
        crc = 0xFFFF;
        return;
    }
    last[0] = last[1];
    last[1] = last[2];
    last[2] = last[3];
    last[3] = t;
    s = 0;
    for (i = 0; i < 4; i++)
        s += last[i];
    light_preamble = 0;
    if (s < 36 || s > 240)               /* U = 30 to 200 ms */
        return;
    for (i = 0; i < 4; i++) {
        d = last[i] > s / 4 ? last[i] - s / 4 : s / 4 - last[i];
        if (d > s / 16 + 1)
            return;
    }
    light_preamble = (uint8_t)s;
}

static uint8_t data(uint8_t t)
{
    uint16_t x = (uint16_t)t * 24, limit = (uint16_t)light_preamble * 5;
    uint8_t v;

    if (x < (uint16_t)light_preamble * 3)           /* under 1.5 U */
        return fail();
    for (v = 0; x >= limit; v++) {
        if (v == 3 && x >= (uint16_t)light_preamble * 11)       /* over 5.5 U */
            return fail();
        if (v == 3)
            break;
        limit += (uint16_t)light_preamble * 2;
    }
    byte = byte << 2 | v;
    bits += 2;
    if (bits == 8) {
        bits = 0;
        if (!count) {
            light_length = (byte & 0x1F) - 1;
            if ((byte & 0xE0) != VERSION || (uint8_t)(light_length - 1) > LIGHT_MAX - 4)
                return fail();           /* not for us */
        }
        light_frame[count++] = byte;
        add_to_crc(byte);
        if (count == light_length + 3) {
            if (crc)
                return fail();
            light_restart();
#ifdef REPORT
            light_good++;
#endif
            return LIGHT_DONE;
        }
    }
    return count ? LIGHT_RECEIVING : LIGHT_IDLE;
}

uint8_t light_tick(void)
{
    uint16_t v = 0;
    uint8_t i, t;

    for (i = 0; i < 4; i++)
        v += hal_adc(ADC_CH_LIGHT);
#ifdef REPORT
    if (v < light_low)
        light_low = v;
    if (v > light_high)
        light_high = v;
#endif
    if (age < TIMEOUT && ++age == TIMEOUT)
        return fail();

    if (bright) {
        if (v < extreme) {
            extreme = v;
        } else if (v > extreme + STEP(extreme)) {
            bright = 0;
            extreme = v;
        }
    } else if (v > extreme) {
        extreme = v;
    } else if (v + STEP(extreme) < extreme) {
        bright = 1;
        extreme = v;
        t = age;
        age = 0;
        if (started)
            return data(t);
        if (t < TIMEOUT)
            preamble(t);
    }
    return count ? LIGHT_RECEIVING : LIGHT_IDLE;
}
