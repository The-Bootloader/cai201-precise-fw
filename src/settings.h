/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* User settings, kept in the DS1302's battery-backed RAM. */
#ifndef SETTINGS_H
#define SETTINGS_H
#include <stdint.h>
#include "ds1302.h"

/* Exactly fills the 31 bytes of RAM */
#define SETTINGS_MAGIC 0xC7      /* change when the layout changes */
#define SETTINGS_V2    0xC2      /* earlier layouts: settings_load converts them */
#define SETTINGS_V3    0xC3
#define SETTINGS_V4    0xC4
#define SETTINGS_V5    0xC5
#define SETTINGS_V6    0xC6

#define MAX_ALARMS 5
#define MAX_CORR   900           /* 9 s per day */
#define T0_MAX     201
#define T0_TENTHS(t0) ((t0) + 149)

typedef struct {
    uint8_t hour : 5;
    uint8_t on : 1;
    uint8_t min;
} alarm_t;

typedef struct {
    uint8_t magic;
    uint8_t h24 : 1;
    uint8_t daily : 1;           /* alarms every day, else Monday to Friday */
    uint8_t auto_bright : 1;
    uint8_t fahrenheit : 1;
    uint8_t bright : 2;          /* 1..3 */
    uint8_t spare_bit : 1;       /* 0 */
    uint8_t mute : 1;            /* 1 = no spoken prompts */
    uint8_t chime_from, chime_to;
    uint8_t alarms : 3;          /* alarms in use: 1..MAX_ALARMS */
    uint8_t color_mode : 3;      /* dC-1..4 */
    alarm_t alarm[MAX_ALARMS];
    int8_t temp_offset;          /* C */
    uint8_t color[4];            /* low 4 bits: by PAGE_* (dC-1), high 4 bits: by digit (dC-2) */
    uint8_t tune : 4;            /* 0..ALARM_TUNES-1 */
    uint8_t pages : 3;           /* dP-1..4 */
    int16_t time_corr;           /* 0.01 s per day, -MAX_CORR..MAX_CORR */
    uint8_t dst : 4;             /* daylight saving schedule 1..DST_MAX, or 0 = off: dst.c */
    uint8_t dst_on : 1;          /* the clock is on summer time now */
    uint8_t spare[5];            /* 0 */
    uint8_t t0;                  /* temperature at which the crystal runs fastest, 15.0 C = 1 ..
                                    35.0 C = T0_MAX; 0 = no temperature compensation */
    uint8_t sum;
} settings_t;

typedef char settings_must_fill_rtc_ram[sizeof(settings_t) == RTC_RAM_SIZE ? 1 : -1];

extern __xdata settings_t cfg;

void settings_load(void);        /* defaults if the RAM contents are not valid */
void settings_save(void);
void settings_reset(void);       /* defaults, saved */

#endif
