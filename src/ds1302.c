/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "board.h"
#include "ds1302.h"

#define CMD_SECONDS  0x80        /* +2 per register; bit 0 set = read */
#define CMD_HOUR     0x84
#define CMD_DATE     0x86
#define CMD_MONTH    0x88
#define CMD_WDAY     0x8A
#define CMD_YEAR     0x8C
#define CMD_PROTECT  0x8E
#define CMD_CHARGER  0x90
#define CMD_CLOCK_BURST 0xBE
#define CMD_RAM_BURST   0xFE

__xdata rtc_t rtc;

/* The RTC test (src/rtctest.c) also uses the low-level functions: it builds this file with RTC_RAW. */
#ifdef RTC_RAW
#define RAW
#else
#define RAW static
#endif

/* At least 250 ns clock phases (5 V) at 22 MHz */
#define NOP() __asm__("nop")
#define DELAY() do { NOP(); NOP(); NOP(); NOP(); NOP(); NOP(); } while (0)

RAW void send(uint8_t b)
{
    uint8_t i;

    for (i = 8; i; i--) {
        RTC_IO = b & 1;
        b >>= 1;
        DELAY();
        RTC_SCLK = 1;
        DELAY();
        RTC_SCLK = 0;
    }
}

/* Data appears after each falling edge, starting with the command's last one. */
RAW uint8_t receive(void)
{
    uint8_t i, b = 0;

    RTC_IO = 1;                  /* release the pin */
    for (i = 8; i; i--) {
        DELAY();
        b >>= 1;
        if (RTC_IO)
            b |= 0x80;
        RTC_SCLK = 1;
        DELAY();
        RTC_SCLK = 0;
    }
    return b;
}

RAW void start(uint8_t cmd)
{
    RTC_SCLK = 0;
    RTC_CE = 1;
    DELAY(); DELAY(); DELAY(); DELAY();   /* CE setup: 1 us */
    send(cmd);
}

RAW void stop(void)
{
    RTC_CE = 0;
    RTC_IO = 1;
    DELAY(); DELAY(); DELAY(); DELAY();   /* CE inactive: 1 us */
}

RAW void write_reg(uint8_t cmd, uint8_t v)
{
    start(cmd);
    send(v);
    stop();
}

static uint8_t to_bcd(uint8_t v)
{
    return ((v / 10) << 4) | (v % 10);
}

static uint8_t from_bcd(uint8_t v)
{
    if ((v & 0x0F) > 9 || v > 0x99)
        return 0xFF;
    return (v >> 4) * 10 + (v & 0x0F);
}

static uint8_t month_days(uint8_t month, uint8_t year)
{
    if (month == 2)
        return (year & 3) ? 28 : 29;          /* right for 2000..2099 */
    if (month == 4 || month == 6 || month == 9 || month == 11)
        return 30;
    return 31;
}

uint8_t days_in_month(void)
{
    return month_days(rtc.month, rtc.year);
}

/* Sakamoto's method */
static void update_wday(void)
{
    static const __code uint8_t t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    uint16_t y = 2000 + rtc.year;
    uint8_t w;

    if (rtc.month < 3)
        y--;
    w = (y + y / 4 - y / 100 + y / 400 + t[rtc.month - 1] + rtc.day) % 7;
    rtc.wday = w ? w : 7;
}

void rtc_init(void)
{
    write_reg(CMD_PROTECT, 0);
    write_reg(CMD_CHARGER, 0);   /* never charge the CR1220 */
}

uint8_t rtc_read(void)
{
    static __xdata uint8_t r[7];
    uint8_t i, hour;

    start(CMD_CLOCK_BURST | 1);
    for (i = 0; i < 7; i++)
        r[i] = receive();
    stop();

    if (r[0] & 0x80)
        return 0;                /* clock halted: the time was lost */
    hour = r[2];
    if (hour & 0x80) {           /* 12-hour format left by other firmware */
        i = from_bcd(hour & 0x1F);
        if (i < 1 || i > 12)
            return 0;
        i %= 12;
        if (hour & 0x20)
            i += 12;
    } else {
        i = from_bcd(hour);
    }
    r[2] = i;
    r[0] = from_bcd(r[0]);
    r[1] = from_bcd(r[1]);
    r[3] = from_bcd(r[3]);
    r[4] = from_bcd(r[4]);
    r[6] = from_bcd(r[6]);
    if (r[0] > 59 || r[1] > 59 || r[2] > 23 || r[6] > 99 ||
        r[4] < 1 || r[4] > 12 || r[3] < 1 || r[3] > month_days(r[4], r[6]))
        return 0;

    rtc.sec = r[0];
    rtc.min = r[1];
    rtc.hour = r[2];
    rtc.day = r[3];
    rtc.month = r[4];
    rtc.year = r[6];
    update_wday();
    return 1;
}

/* Writing the seconds does not restart the current second on every chip (the user's does not: docs/RTCTEST.md).
   Restarting after a halt does, at once: the next second begins 1 s after the restart. So the seconds are
   always written with the halt bit (7) set, then again without it. The halt lasts well under 1 ms. */
void rtc_write(void)
{
    update_wday();
    start(CMD_CLOCK_BURST);
    send(to_bcd(rtc.sec));
    send(to_bcd(rtc.min));
    send(to_bcd(rtc.hour));      /* bit 7 clear: 24-hour */
    send(to_bcd(rtc.day));
    send(to_bcd(rtc.month));
    send(rtc.wday);
    send(to_bcd(rtc.year));
    send(0);                     /* a burst must include the write-protect register */
    stop();
    rtc_write_seconds(rtc.sec);  /* the second begins now */
}

void rtc_write_date(void)
{
    update_wday();
    write_reg(CMD_DATE, to_bcd(rtc.day));
    write_reg(CMD_MONTH, to_bcd(rtc.month));
    write_reg(CMD_WDAY, rtc.wday);
    write_reg(CMD_YEAR, to_bcd(rtc.year));
}

#ifdef DST
void rtc_write_hour(void)
{
    write_reg(CMD_HOUR, to_bcd(rtc.hour));
}
#endif

void rtc_write_seconds(uint8_t s)
{
    s = to_bcd(s);
    write_reg(CMD_SECONDS, s | 0x80);
    write_reg(CMD_SECONDS, s);
}

void rtc_ram_read(__xdata uint8_t *dst)
{
    uint8_t i;

    start(CMD_RAM_BURST | 1);
    for (i = 0; i < RTC_RAM_SIZE; i++)
        *dst++ = receive();
    stop();
}

void rtc_ram_write(const __xdata uint8_t *src)
{
    uint8_t i;

    start(CMD_RAM_BURST);
    for (i = 0; i < RTC_RAM_SIZE; i++)
        send(*src++);
    stop();
}
