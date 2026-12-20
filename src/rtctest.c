/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* RTC test (make rtc-test-flash, then make monitor). Not part of the clock firmware.
   Measures what the clock's sub-second timing depends on, on the actual clock chip, which may not be a
   genuine DS1302. It uses the clock firmware's own DS1302 functions, so it tests exactly what the clock does:
   - writing the seconds restarts the second (the next one is a whole second later). The nightly correction
     (one register) and setting the time (page, buttons: a burst of all registers) rely on it. The firmware
     writes them with a halt and a restart, which works on chips where a plain write does not restart the second;
   - which kind of chip it is: does a plain write (no halt) restart the second, as on a genuine DS1302?;
   - writing the hour, the date, the write protection and the charger, and reading, do not disturb the second
     (daylight saving time, every power-on, the clock's own reading).
   Each trial is undone, so the clock's time stays right to a few ms if the chip behaves as expected.
   Times are measured with the MCU's timer, calibrated against the chip's own seconds, and shown in ms of the chip.
   Reports on P3.1/TxD at 9600 baud. docs/RTCTEST.md explains the results. */
#include "board.h"
#define RTC_RAW                          /* the low-level DS1302 functions */
#include "ds1302.h"

#define CMD_SECONDS_READ 0x81
#define CMD_CLOCK_BURST  0xBE

/* ---- Time: timer 0 counts CPU cycles, its overflows extend it to 32 bits (194 s) ---- */
static volatile __data uint16_t overflows;

void timer0_isr(void) __interrupt(1)
{
    overflows++;
}

static uint32_t now(void)
{
    uint16_t o;
    uint8_t h, l;

    do {
        o = overflows;
        h = TH0;
        l = TL0;
    } while (o != overflows || h != TH0);
    WDT_CONTR = 0x37;
    return (uint32_t)o << 16 | (uint16_t)h << 8 | l;
}

static __xdata uint32_t second;          /* cycles in one of the chip's seconds */

/* cycles to microseconds of the chip, by long division: up to 194 s (2^32 cycles) */
static uint32_t us_of(uint32_t a)
{
    static __xdata uint32_t q, r, f;
    uint8_t i;

    q = a / second;
    r = a % second;
    f = 0;

    for (i = 0; i < 3; i++) {
        r *= 100;
        f = f * 100 + r / second;
        r %= second;
    }
    return q * 1000000UL + f;
}

/* the same, signed: up to 97 s either way */
static int32_t us(int32_t c)
{
    return c < 0 ? -(int32_t)us_of(-c) : (int32_t)us_of(c);
}

static uint32_t cycles(uint32_t ms)
{
    return second / 1000 * ms + second % 1000 * ms / 1000;
}

static uint32_t cycles_us(uint32_t u)
{
    return second / 1000 * (u / 1000) + second / 1000 * (u % 1000) / 1000;
}

static void wait_until(uint32_t t)
{
    while ((int32_t)(now() - t) < 0)
        ;
}

/* ---- Serial ---- */
static void ch(char c)
{
    SBUF = c;
    while (!TI)
        ;
    TI = 0;
}

static void text(const __code char *s)
{
    while (*s)
        ch(*s++);
}

static void number(uint32_t v)
{
    uint32_t div = 1000000000UL;

    while (div > 1 && v < div)
        div /= 10;
    for (; div; div /= 10)
        ch('0' + v / div % 10);
}

/* microseconds as ms with one decimal, signed if asked */
static void ms(int32_t u, uint8_t sign)
{
    if (u < 0) {
        ch('-');
        u = -u;
    } else if (sign) {
        ch('+');
    }
    u = (u + 50) / 100;
    number(u / 10);
    ch('.');
    ch('0' + u % 10);
}

/* ---- The chip ---- */
static uint8_t seconds(void)             /* BCD, with the halt bit */
{
    uint8_t v;

    start(CMD_SECONDS_READ);
    v = receive();
    stop();
    return v;
}

static uint8_t bcd(uint8_t v)
{
    return (v >> 4) * 10 + (v & 15);
}

/* Waits for the seconds to change: the moment (midway between the last two readings) and the new value.
   0xFF if they do not change within 3 s. */
static __xdata uint32_t edge;
static __xdata uint32_t poll;            /* longest time between two readings */

static uint8_t next_second(void)
{
    static __xdata uint32_t t0, before, after;
    uint8_t first = seconds(), v;

    t0 = before = now();

    for (;;) {
        v = seconds();
        after = now();
        if (after - before > poll)
            poll = after - before;
        if (v != first)
            break;
        if (after - t0 > FOSC * 3)
            return 0xFF;
        before = after;
    }
    edge = before + (after - before) / 2;
    return bcd(v & 0x7F);
}

/* An edge with the seconds in [lo, hi], so that what follows stays within the minute */
static uint8_t edge_between(uint8_t lo, uint8_t hi)
{
    uint8_t s;

    do
        s = next_second();
    while (s != 0xFF && (s < lo || s > hi));
    return s;
}

/* ---- Trials ---- */
enum { SINGLE, SINGLE_PLUS, BURST, PLAIN, HOUR, DATE, INIT, READS };

static const __code char * const __code names[] = {
    "seconds alone, same value  (nightly correction)",
    "seconds alone, value + 1   (nightly correction)",
    "all registers, burst       (setting the time)  ",
    "plain seconds write, no halt (kind of chip)    ",
    "hour alone, same value     (summer time)       ",
    "date alone, same value     (summer time, menu) ",
    "protection and charger     (every power-on)    ",
    "300 ms of burst reads      (normal running)    ",
};

static __xdata int32_t moved;            /* us that a trial moved the chip's time; 1e9 = no second came */
static __xdata int32_t after;            /* us from the end of the write to the next second */
static __xdata uint8_t failed;
static __xdata uint8_t no_restart, disturbed;   /* which kind of difference */

/* Puts the chip's time back by the us it moved. Relies on a seconds write restarting the second. */
static __xdata uint32_t write_time;     /* cycles from calling rtc_write_seconds to the restart (two writes) */

static void undo(int32_t m)
{
    static __xdata int32_t truth, n;
    uint8_t x;

    if (m > -3000 && m < 3000)
        return;                          /* within what the MCU's timer can tell (its own clock drifts) */
    x = edge_between(3, 55);
    if (x == 0xFF)
        return;
    n = (m + (m < 0 ? -500000L : 500000L)) / 1000000L;   /* whole seconds */
    if (m - n * 1000000L > -3000 && m - n * 1000000L < 3000) {
        /* the trial did not restart the second: only whole seconds to undo, if any. A plain write (no halt),
           mid-second, keeps clear of the edges and does not restart the second where a halt would. */
        if (n) {
            wait_until(edge + cycles(500));
            write_reg(0x80, ((uint8_t)(x - n) / 10) << 4 | (uint8_t)(x - n) % 10);
        }
        return;
    }
    truth = (int32_t)x * 1000000L - m;   /* the right time at this edge, us into the minute */
    n = (truth + 30000) / 1000000L + 1;   /* the next whole second, at least 30 ms away */
    if (truth < 0)
        n = 1;
    wait_until(edge + cycles_us(n * 1000000L - truth) - write_time);
    rtc_write_seconds((uint8_t)n);
}

static void trial(uint8_t kind, uint16_t at)
{
    static __xdata uint32_t e, t, end;
    uint8_t s, u, i;

    moved = 1000000000L;
    s = edge_between(3, 52);
    if (s == 0xFF)
        return;
    e = edge;
    rtc_read();                          /* the full time of this second, for the burst */
    wait_until(e + cycles(at));
    switch (kind) {
    case SINGLE:
        rtc_write_seconds(s);
        break;
    case SINGLE_PLUS:
        rtc_write_seconds(s + 1);
        break;
    case BURST:
        rtc_write();
        break;
    case PLAIN:
        write_reg(0x80, (s / 10) << 4 | s % 10);
        break;
    case HOUR:
        rtc_write_hour();
        break;
    case DATE:
        rtc_write_date();
        break;
    case INIT:
        rtc_init();
        break;
    case READS:
        t = now();
        while (now() - t < cycles(300))
            rtc_read();
        break;
    }
    end = now();
    u = next_second();
    if (u == 0xFF)
        return;
    after = us(edge - end);
    i = u >= s ? u - s : u + 60 - s;     /* whole seconds the chip moved on */
    moved = (int32_t)i * 1000000L - us(edge - e);
    undo(moved);
}

/* Expected: 0 = the time is undisturbed; else the moment of the write (ms after the edge) with a restart */
static void run(uint8_t kind, uint16_t at, uint8_t restarts)
{
    static __xdata int32_t want, d;

    trial(kind, at);
    text("  ");
    text(names[kind]);
    text(" at ");
    number(at);
    text(" ms: ");
    if (moved == 1000000000L) {
        text("NO SECOND CAME: chip stopped?\r\n");
        failed++;
        return;
    }
    text("next second ");
    ms(after, 0);
    text(" ms after the write, time moved ");
    ms(moved, 1);
    text(" ms");
    /* moved = what the write did: a restart loses the part of the second gone, a + 1 adds a second */
    want = restarts ? (kind == SINGLE_PLUS ? 1000000L : 0) - (int32_t)at * 1000 : 0;
    d = moved - want;
    if (kind == PLAIN) {
        text(d > -3000 && d < 3000 ? ": restarts, like a genuine DS1302" :
             moved > -3000 && moved < 3000 ? ": does not restart, unlike a genuine DS1302" : ": NEITHER");
    } else if (d > -3000 && d < 3000) {
        text(": as expected");
    } else {
        text(restarts ? ": DIFFERENT, the second did not restart" : ": DIFFERENT, the second was disturbed");
        failed++;
        if (restarts)
            no_restart++;
        else
            disturbed++;
    }
    text("\r\n");
}

/* ---- The clock-halt bit (bit 7 of the seconds): does restarting after a halt begin a new second? ---- */
#define CMD_SECONDS 0x80
static __xdata int32_t restart = -1;     /* us from the restart to the first second; -1 = not known */
static __xdata int32_t restart_lo, restart_hi;
static __xdata uint8_t halt_counts, halt_beat, halt_trials;


static void halt_trial(uint16_t at, uint16_t hold)
{
    static __xdata uint32_t e, t, end;
    static __xdata int32_t d, beat;
    uint8_t s, u, i, counted = 0;

    s = edge_between(3, 50);
    if (s == 0xFF)
        return;
    e = edge;
    wait_until(e + cycles(at));
    write_reg(CMD_SECONDS, (s / 10) << 4 | s % 10 | 0x80);
    t = now();
    while (now() - t < cycles(hold))
        if ((seconds() & 0x7F) != ((s / 10) << 4 | s % 10))
            counted = 1;
    write_reg(CMD_SECONDS, (s / 10) << 4 | s % 10);
    end = now();
    u = next_second();
    text("  halt at ");
    number(at);
    text(" ms, held ");
    number(hold);
    text(" ms: ");
    halt_trials++;
    if (u == 0xFF) {
        text("NO SECOND CAME after the restart\r\n");
        halt_counts++;
        return;
    }
    d = us(edge - end);
    beat = us(edge - e) % 1000000L;      /* 0 or 1000 ms: on the beat from before the halt */
    if (beat > 500000L)
        beat -= 1000000L;
    i = u >= s ? u - s : u + 60 - s;
    moved = (int32_t)i * 1000000L - us(edge - e);
    text("first second ");
    ms(d, 0);
    text(" ms after the restart, ");
    ms(beat, 1);
    text(" ms from the old beat");
    if (counted) {
        text(", KEPT COUNTING while halted");
        halt_counts++;
    }
    if (beat > -2000 && beat < 2000) {
        text(" (on it)");
        halt_beat++;
    }
    text("\r\n");
    if (hold <= 1000) {                  /* longer: the crystal stops and takes a while to start again */
        if (restart < 0)
            restart_lo = restart_hi = d;
        if (d < restart_lo)
            restart_lo = d;
        if (d > restart_hi)
            restart_hi = d;
        restart = (restart_lo + restart_hi) / 2;
    }
    undo(moved);
}

static void halts(void)
{
    static const __code uint16_t at[] = { 100, 400, 700, 900, 250, 600, 800 };
    static const __code uint16_t hold[] = { 200, 200, 200, 200, 50, 1000, 2500 };
    uint8_t i;

    restart = -1;
    halt_counts = halt_beat = halt_trials = 0;
    text("Clock halt (bit 7 of the seconds) held for a while, then restart (the firmware's own halt is under 1 ms):\r\n");
    for (i = 0; i < 7; i++)
        halt_trial(at[i], hold[i]);
    if (halt_counts) {
        text("Halt: the chip does not stop, or does not start again: no use.\r\n");
    } else if (halt_beat * 2 > halt_trials || restart_hi - restart_lo > 3000) {
        text("Halt: the restart keeps the old beat, or varies: no use.\r\n");
    } else {
        text("Halt up to 1 s: a restart begins a new second, the first one ");
        ms(restart, 0);
        text(" ms later (spread ");
        ms(restart_hi - restart_lo, 0);
        text(" ms).\r\n");
    }
}

static void beeps(uint8_t n, uint16_t ms_on)
{
    static __xdata uint32_t t;

    while (n--) {
        t = now();
        while (now() - t < cycles(ms_on))
            BUZZER = (now() >> 13) & 1;       /* about 1.35 kHz */
        BUZZER = 1;
        t = now();
        wait_until(t + cycles(150));
    }
}

/* Seconds since midnight at a fresh edge, and that edge */
static int32_t day_seconds(void)
{
    if (edge_between(0, 59) == 0xFF)
        return -1;
    rtc_read();
    return ((int32_t)rtc.hour * 60 + rtc.min) * 60 + rtc.sec;
}

static void test(void)
{
    static __xdata int32_t d0, d1;
    static __xdata uint32_t start;
    static const __code uint16_t at[] = { 100, 300, 500, 700, 900 };
    static __xdata uint32_t e0, p, lo, hi;
    uint8_t i;

    lo = 0xFFFFFFFFUL;
    hi = 0;
    failed = no_restart = disturbed = 0;
    poll = 0;
    text("\r\n\r\nRTC test: what the clock's sub-second timing relies on. About 2 minutes. Times in ms of the chip.\r\n");
    rtc_init();
    if (!rtc_read()) {
        text("The chip had stopped or held an invalid time: started it at 2026-01-01 12:00:00. Set the time afterwards.\r\n");
        rtc.year = 26;
        rtc.month = 1;
        rtc.day = 1;
        rtc.hour = 12;
        rtc.min = 0;
        rtc.sec = 0;
        rtc_write();
    }
    second = FOSC;                       /* until calibrated */
    if (next_second() == 0xFF) {
        text("The seconds do not change: the chip's crystal does not run. Stopping.\r\n");
        failed = 1;
        return;
    }
    e0 = edge;
    for (i = 0; i < 5; i++) {
        if (next_second() == 0xFF) {
            text("The seconds stopped changing. Stopping.\r\n");
            failed = 1;
            return;
        }
        p = edge - e0;
        e0 = edge;
        if (p < lo)
            lo = p;
        if (p > hi)
            hi = p;
    }
    second = (lo + hi) / 2;
    text("The chip's seconds: 5 of them differ by ");
    number((hi - lo) * 1000000UL / second);
    text(" us at most (want under 500: reading does not disturb them).\r\n");
    text("MCU clock: ");
    number(second);
    text(" cycles a second (nominal 22118400, any value works). Readings every ");
    number(poll * 1000000UL / second);
    text(" us at most.\r\n");
    if (hi - lo > second / 2000)
        failed++;

    p = now();                           /* two register writes, like rtc_write_seconds: harmless ones */
    write_reg(0x8E, 0);
    write_reg(0x8E, 0);
    write_time = now() - p;
    d0 = day_seconds();
    start = edge;
    text("The firmware's writes, which must restart the second (time moved = minus the part of the second gone):\r\n");
    for (i = 0; i < 5; i++)
        run(SINGLE, at[i], 1);
    run(SINGLE_PLUS, 300, 1);
    run(SINGLE_PLUS, 700, 1);
    for (i = 0; i < 5; i++)
        run(BURST, at[i], 1);
    text("Kind of chip (for information):\r\n");
    run(PLAIN, 300, 1);
    run(PLAIN, 700, 1);
    text("Must leave the second alone (time moved 0):\r\n");
    run(HOUR, 500, 0);
    run(DATE, 500, 0);
    run(INIT, 500, 0);
    run(READS, 500, 0);
    halts();
    d1 = day_seconds();
    if (d0 >= 0 && d1 >= 0) {
        d1 = (d1 - d0 + 86400L) % 86400L;
        text("The clock's time moved ");
        ms(d1 * 1000000L - (int32_t)us_of(edge - start), 1);
        text(" ms in all, from the start of the trials (want under 10: undoing them worked).\r\n");
    }
}

void main(void)
{
    uint8_t n;

    BUZZER = 1;
    RTC_CE = 0;
    RTC_SCLK = 0;
    DISP_EN = 0;
    P1M1 = P1_ANALOG;
    P1M0 = P1_PUSHPULL;
    P3M1 = 0;
    P3M0 = P3_PUSHPULL;
    P5M1 = 0;
    P5M0 = 0x30;

    /* UART1 8N1, 9600 baud from timer 2; timer 0 free-running in 1T mode with an interrupt */
    T2H = (65536UL - FOSC / 4 / 9600) >> 8;
    T2L = (65536UL - FOSC / 4 / 9600) & 0xFF;
    AUXR = 0x95;
    SCON = 0x50;
    TMOD = 0;
    TL0 = 0;
    TH0 = 0;
    TR0 = 1;
    ET0 = 1;
    EA = 1;

    second = FOSC;
    beeps(1, 300);                       /* running */
    for (;;) {
        test();
        text(failed ? "RESULT: the chip DIFFERS from what the clock relies on, see the lines marked above.\r\n"
                    : "RESULT: the chip behaves as the clock relies on.\r\n");
        if (no_restart)
            text("Meaning: setting the time (page or buttons) can leave the clock up to 1 s off, and the nightly\r\n"
                 "correction works in whole seconds only. Even a halt does not restart the second on this chip.\r\n");
        if (disturbed)
            text("Meaning: the write marked above shifts the clock's time by part of a second each time it happens.\r\n");
        text("Each trial was undone: the time should still be right within a few ms. Again in 30 s; "
             "flash the clock firmware (make flash) when done.\r\n");
        beeps(failed ? 3 : 1, failed ? 150 : 600);
        for (n = 0; n < 30; n++)
            next_second();
    }
}
