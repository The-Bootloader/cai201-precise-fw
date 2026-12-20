/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Receives data sent as flashes of light to the light sensor. Signal: docs/LIGHT.md
   Only with LIGHT defined (see Makefile). */
#ifndef LIGHT_H
#define LIGHT_H
#include <stdint.h>

#define LIGHT_MAX 33             /* longest frame in bytes, with length and check value */

enum { LIGHT_IDLE, LIGHT_RECEIVING, LIGHT_DONE, LIGHT_FAILED };

extern __xdata uint8_t light_frame[LIGHT_MAX];       /* [0] = length byte, data from [1] */
extern __idata uint8_t light_length;                 /* bytes of data, when LIGHT_DONE */

#ifdef REPORT                    /* for report.c */
extern __xdata uint16_t light_low, light_high;       /* range of the readings (sums of 4) */
extern __xdata uint8_t light_good, light_bad;        /* frames */
extern __idata uint8_t light_preamble;               /* 12 U in ticks, 0 = nothing is sending */
#endif

uint8_t light_tick(void);        /* every 10 ms. DONE and FAILED are reported once */
void light_restart(void);        /* forget what has been received */
#ifdef LIGHT
uint8_t light_flashing(void);    /* 1 = something is sending: ignore the room's brightness */
#else
#define light_flashing() 0
#endif

#endif
