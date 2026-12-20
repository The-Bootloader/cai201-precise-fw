/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* DS1302 real-time clock and its battery-backed RAM. */
#ifndef DS1302_H
#define DS1302_H
#include <stdint.h>

#define RTC_RAM_SIZE 31

typedef struct {
    uint8_t sec, min, hour;      /* 24-hour */
    uint8_t day, month, year;    /* year 0..99 = 2000..2099 */
    uint8_t wday;                /* 1 = Monday .. 7 = Sunday, calculated from the date */
} rtc_t;

extern __xdata rtc_t rtc;

void rtc_init(void);
uint8_t rtc_read(void);          /* updates rtc; 0 = stopped or invalid, rtc unchanged */
void rtc_write(void);            /* writes all of rtc; the next second begins 1 s after this */
void rtc_write_date(void);       /* writes the date only; the time runs on undisturbed */
void rtc_write_hour(void);       /* the same for the hour */
void rtc_write_seconds(uint8_t s);  /* the next second begins 1 s after this */
uint8_t days_in_month(void);     /* for rtc.month and rtc.year */

void rtc_ram_read(__xdata uint8_t *dst);          /* RTC_RAM_SIZE bytes */
void rtc_ram_write(const __xdata uint8_t *src);

#ifdef RTC_RAW                   /* the RTC test only */
void start(uint8_t cmd);         /* CE high, then the command */
void send(uint8_t b);
uint8_t receive(void);
void stop(void);                 /* CE low */
void write_reg(uint8_t cmd, uint8_t v);
#endif

#endif
