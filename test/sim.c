/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Runs the real firmware image on a model of the CAI-201 board:
   an 8051 core with the STC timers, ADC and watchdog, a DS1302, the display module
   (2x MBI5024 + SM5166P), both sensors, the buttons and the buzzer.
   Instruction timing is approximate. Usage: sim <stc8g|stc15w> <hex> [seconds [rgb|tm1650|tm1637|ht16k33 [classic|traditional [voice]]]]
   With seconds other than 0: no tests, just run and print the serial output and the final screen. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "light_vectors.h"

#define FOSC 22118400ULL
#define MS (FOSC / 1000)

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint64_t u64;

static int is8g;
static int failures, checks;
static u64 now;

/* A fault is something the firmware must never do. Each kind is reported once. */
static void fault(const char *what)
{
    static const char *seen[32];
    static int n;
    for (int i = 0; i < n; i++)
        if (seen[i] == what)
            return;
    if (n < 32)
        seen[n++] = what;
    printf("  FAULT at %.3f s: %s\n", (double)now / FOSC, what);
    failures++;
}

/* ------------------------------------------------------------------ CPU state */
static u8 code[65536], iram[256], sfr[256], xram[1024];
static unsigned code_end, xram_size;
static u16 pc;
static u8 max_sp;
static int in_service;                   /* bit 0: low priority, bit 1: high */
static int irq0, irq1, irq2;             /* timer interrupt flags */
static u16 cnt[3], rel[3];
static u64 adc_done, wdt_clear;
static int busy;                         /* the CPU did something that a repeated loop would not just repeat: see skip() */

#define ACC sfr[0xE0]
#define B_  sfr[0xF0]
#define PSW sfr[0xD0]
#define SP  sfr[0x81]
#define DPL sfr[0x82]
#define DPH sfr[0x83]

/* ------------------------------------------------------------------ pins */
typedef struct { u8 port, bit; } pin_t;
static pin_t SDI, EN, CLK, LE, D0, D1, RTC_CE, RTC_IO, RTC_CK, BUZ;

static int m1(pin_t p) { return sfr[p.port == 0x90 ? 0x91 : p.port == 0xB0 ? 0xB1 : 0xC9] >> p.bit & 1; }
static int latch(pin_t p) { return sfr[p.port] >> p.bit & 1; }
static int out(pin_t p) { return m1(p) ? 0 : latch(p); }   /* a floating pin reads as low */

/* ------------------------------------------------------------------ stimuli */
static int key_set, key_up;
static u64 key_at;                        /* when they last changed */
static int adc_temp, adc_light;

/* Light sensor: GL5516 with 10K to the supply. Its conductance follows the light with a delay,
   longer when it gets darker. Used while ldr_on; otherwise adc_light is the reading. */
static int ldr_on;
static double ldr_g, ldr_goal, ldr_rise = 0.03, ldr_fall = 0.03;       /* s */
static u64 ldr_t;
static double ldr_steady(double lux) { return pow(lux / 10, 0.6) / 7500; }
static void ldr_settle(void)
{
    ldr_g = ldr_goal + (ldr_g - ldr_goal) * exp(-(double)(now - ldr_t) / FOSC / (ldr_goal > ldr_g ? ldr_rise : ldr_fall));
    ldr_t = now;
}
static void ldr_light(double lux) { ldr_settle(); ldr_goal = ldr_steady(lux); }
static int ldr_read(void)
{
    ldr_settle();
    int v = (int)lround(1023 / (1 + 1e4 * ldr_g)) + rand() % 5 - 2;     /* noise */
    return v < 0 ? 0 : v > 1023 ? 1023 : v;
}
static u64 reset_at;

/* ------------------------------------------------------------------ serial output */
/* Shares its pin with the UP button. Printed in a plain run, kept in tx[] for the tests. */
static u64 tx_end, max_gap;               /* max_gap: longest time between two ticks of the main loop */
static int tx_print;
static unsigned tx_n;
static char tx[4096];
static double tx_mark;                   /* DS1302 time at the first character of tx */
static double rtc_time(void);

/* ------------------------------------------------------------------ display */
static uint32_t shreg, shown;
static int p_clk, p_le, p_en, p_dig;
static u64 disp_t;
static u64 lit[4][24];                   /* cycles lit, per digit and output */

static void display_account(void)
{
    if (p_en)
        for (int i = 0; i < 24; i++)
            if (shown >> i & 1)
                lit[p_dig][i] += now - disp_t;
    disp_t = now;
}

static void display_pins(void)
{
    int clk = out(CLK), le = out(LE), en = out(EN), dig = out(D0) | out(D1) << 1;

    static u64 edge;
    if (clk != p_clk || le != p_le) {
        if (now - edge < 3 && now - reset_at > MS) fault("display clock or latch pulse shorter than 130 ns");
        edge = now;
    }
    if (clk && !p_clk)
        shreg = shreg << 1 | (uint32_t)out(SDI);
    if (le != p_le || en != p_en || dig != p_dig || le) {
        display_account();
        if (en && p_en && (dig != p_dig || (le && shown != shreg)))
            fault("display changed while a digit was lit (ghosting)");
        if (le)
            shown = shreg;
    }
    p_clk = clk; p_le = le; p_en = en; p_dig = dig;
}

/* ------------------------------------------------------------------ buzzer */
static int p_buz = 1;
static u64 buz_fall, buz_period;

/* With $BUZZER_LOG set: share of each 2764 cycles (8002.3 Hz) that the buzzer was on, one byte each */
static FILE *buz_log;
static u64 buz_t, buz_on;

static void buzzer_account(int off)
{
    while (buz_log && now > buz_t) {
        u64 end = (buz_t / (FOSC / 8000) + 1) * (FOSC / 8000), to = end < now ? end : now;
        if (!off) buz_on += to - buz_t;
        buz_t = to;
        if (to == end) { putc((int)(buz_on * 255 / (FOSC / 8000)), buz_log); buz_on = 0; }
    }
}

static void buzzer_pins(void)
{
    int b = m1(BUZ) ? 1 : latch(BUZ);
    if (b != p_buz) buzzer_account(p_buz);
    if (!b && p_buz) {
        buz_period = now - buz_fall;
        buz_fall = now;
    }
    p_buz = b;
}

static int tone_hz(void)
{
    if (!p_buz && now - buz_fall > 10 * MS)
        fault("buzzer left switched on");
    return now - buz_fall < 5 * MS && buz_period ? (int)(FOSC / buz_period) : 0;
}

/* ------------------------------------------------------------------ DS1302 */
static u8 rt[9], rram[31], latchd[8];     /* registers in BCD */
static u64 sec_t;
static int r_ce, r_ck, r_bits, r_out = 1, r_read;
static u8 r_cmd, r_byte, r_tx;
static u64 ck_edge, data_t;
static int rtc_noreset;

static int bcd(u8 v) { return (v >> 4) * 10 + (v & 15); }
static u8 tobcd(int v) { return (u8)(v / 10 << 4 | v % 10); }

static void rtc_run(void)
{
    static const int ml[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    while (now >= sec_t + FOSC) {
        sec_t += FOSC;
        if (rt[0] & 0x80)
            continue;
        int s = bcd(rt[0]) + 1, m = bcd(rt[1]), h = bcd(rt[2]);
        int d = bcd(rt[3]), mo = bcd(rt[4]), y = bcd(rt[6]);
        if (s == 60) { s = 0; m++; }
        if (m == 60) { m = 0; h++; }
        if (h == 24) {
            h = 0; d++;
            rt[5] = rt[5] % 7 + 1;
            if (d > ml[mo - 1] + (mo == 2 && y % 4 == 0)) { d = 1; mo++; }
            if (mo == 13) { mo = 1; y = (y + 1) % 100; }
        }
        rt[0] = tobcd(s); rt[1] = tobcd(m); rt[2] = tobcd(h);
        rt[3] = tobcd(d); rt[4] = tobcd(mo); rt[6] = tobcd(y);
    }
}

static u8 rtc_get(int i)
{
    int a = r_cmd >> 1 & 31, ram = r_cmd & 0x40;
    if (a == 31)
        return ram ? (i < 31 ? rram[i] : 0) : (i < 8 ? latchd[i] : 0);
    return ram ? rram[a] : (a < 9 ? rt[a] : 0);
}

static void rtc_put(int i, u8 v)
{
    int a = r_cmd >> 1 & 31, ram = r_cmd & 0x40;
    if (a == 31)
        a = i;
    else if (i)
        return;
    if (!ram && a == 7) { rt[7] = v; return; }
    if (rt[7] & 0x80) { fault("DS1302 write while write-protected"); return; }
    if (ram) { if (a < 31) rram[a] = v; return; }
    /* SIM_RTC (src/rtctest.c must tell them apart): unset, a DS1302 as specified; noreset, like the user's chip
       (docs/RTCTEST.md): writing the seconds does not restart the second, restarting after a halt does, and after
       a halt of over 1 s the crystal needs time to start again (0.33 s after 2.5 s); gated, a halt only stops the
       counting */
    if (a == 0) {
        static u64 halted_at;
        int restarted = (rt[0] & 0x80) && !(v & 0x80);
        double held = (double)(now - halted_at) / FOSC;
        if (!(rt[0] & 0x80) && (v & 0x80)) {
            halted_at = now;
            if (getenv("SHOW_CORR"))
                printf("  halt at %.4f s into second %d\n", (double)(int64_t)(now - sec_t) / FOSC, bcd(rt[0] & 0x7F));
        }
        if (!rtc_noreset)
            sec_t = now;
        else if (rtc_noreset == 1 && restarted)
            sec_t = now + (u64)((held > 1 ? (held - 1) * 0.222 : 0) * FOSC);
    }
    if (a < 9) rt[a] = v;
}

static void rtc_pins(void)
{
    int ce = out(RTC_CE), ck = out(RTC_CK);

    if (ce != r_ce) {
        /* pc == 0 is the power-on pin state, before any code has run */
        r_ce = ce; r_bits = 0; r_read = 0; r_out = 1; ck_edge = now;
        if (ce && ck && pc) fault("DS1302 CE raised with SCLK high");
        r_ck = ck;
        return;
    }
    if (!ce || ck == r_ck)
        return;
    if (now - ck_edge < 6) fault("DS1302 clock phase shorter than 250 ns");
    ck_edge = now;
    r_ck = ck;
    if (ck) {
        if (r_read) return;
        r_byte = (u8)(r_byte >> 1 | (out(RTC_IO) ? 0x80 : 0));
        if (++r_bits % 8) return;
        if (r_bits == 8) {
            r_cmd = r_byte;
            if (!(r_cmd & 0x80)) fault("bad DS1302 command");
            rtc_run();
            memcpy(latchd, rt, 8);
        } else {
            rtc_put(r_bits / 8 - 2, r_byte);
        }
    } else if (r_bits >= 8 && (r_cmd & 1)) {
        int n = r_bits - 8;               /* data bit number; r_bits counts on from the command */
        r_read = 1;
        if (n % 8 == 0) r_tx = rtc_get(n / 8);
        r_out = r_tx >> (n % 8) & 1;
        data_t = now;
        r_bits++;
    }
}

/* ------------------------------------------------------------------ two-wire display */
/* Models TM1650, TM1637 or HT16K33, or none. Logs the bytes it accepts. */
static const char *i2c_dev = "";
static int i_scl = 1, i_sda = 1, i_bits = -1, i_n, i_ack, i_sel;
static u64 i_edge;
static u8 i_byte, i_disp[16], i_first, i_second, i_ctl;

static void i2c_pins(void)
{
    if (!*i2c_dev) return;
    int scl = latch(D0), sda = latch(D1), t37 = !strcmp(i2c_dev, "tm1637");
    if (scl != i_scl) {
        if (now - i_edge < 22 && now - reset_at > MS) fault("display SCL phase shorter than 1 us");
        i_edge = now;
    }
    if (scl && i_scl && sda != i_sda) {
        i_bits = sda ? -1 : 0; i_n = 0; i_ack = 0; i_sel = 0;
    } else if (scl && !i_scl && i_bits >= 0 && i_bits < 8) {
        i_byte = t37 ? (u8)(i_byte >> 1 | sda << 7) : (u8)(i_byte << 1 | sda);
        i_bits++;
    } else if (!scl && i_scl) {
        if (i_bits == 8) {
            i_bits = 9;
            if (!i_n) {
                i_first = i_byte;
                i_sel = t37 || (!strcmp(i2c_dev, "tm1650") ? (i_byte == 0x48 || (i_byte & 0xF9) == 0x68) : i_byte == 0xE0);
                if (t37 && (i_byte & 0xC0) == 0x80) i_ctl = i_byte;
            } else if (i_sel) {
                if (t37 && (i_first & 0xC0) == 0xC0) i_disp[(i_first + i_n - 1) & 15] = i_byte;
                if (!strcmp(i2c_dev, "tm1650")) { if (i_first == 0x48) i_ctl = i_byte; else i_disp[i_first >> 1 & 3] = i_byte; }
                if (!strcmp(i2c_dev, "ht16k33")) { if (i_n == 1) i_second = i_byte; else i_disp[(i_second + i_n - 2) & 15] = i_byte; if (i_n == 1 && (i_byte & 0xF0) == 0x80) i_ctl = i_byte; }
            }
            i_n++;
            i_ack = i_sel;
        } else if (i_bits == 9) {
            i_bits = 0; i_ack = 0;
        }
    }
    i_scl = scl; i_sda = sda;
}

/* ------------------------------------------------------------------ SFR access */
static u8 sfr_read(u8 a, int rmw)
{
    u8 v = sfr[a];
    if ((a >= 0x8A && a <= 0x8D) || a == 0x88 || r_read) busy = 1;        /* depends on the time */
    switch (a) {
    case 0x98: if (tx_end && now >= tx_end) { tx_end = 0; sfr[0x98] |= 2; } return sfr[0x98];
    case 0x88: return (u8)((v & 0x5F) | (irq0 ? 0x20 : 0) | (irq1 ? 0x80 : 0));
    case 0x8A: return (u8)cnt[0];
    case 0x8C: return (u8)(cnt[0] >> 8);
    case 0x8B: return (u8)cnt[1];
    case 0x8D: return (u8)(cnt[1] >> 8);
    case 0x90: case 0xB0: case 0xC8:
        if (rmw) return v;
        if (a == 0xB0) {
            if (key_set) v &= (u8)~1;
            if (key_up) v &= (u8)~2;
        }
        if (a == 0xC8 && i_ack) v &= (u8)~(1 << D1.bit);
        if (a == RTC_IO.port && r_ce && r_read) {
            if (now - data_t < 5) fault("DS1302 data read less than 200 ns after the clock edge");
            if (!latch(RTC_IO)) fault("MCU drives the DS1302 data pin during a read");
            if (!r_out) v &= (u8)~(1 << RTC_IO.bit);
        }
        return v;
    case 0xBC:
        if (adc_done && now >= adc_done) v |= is8g ? 0x20 : 0x10;
        return v;
    }
    return v;
}

static void sfr_write(u8 a, u8 v)
{
    int t = -1, hi = 0, run = 0;
    if (a != 0xE0 && a != 0xF0 && a != 0xD0 && a != 0x81 && a != 0x82 && a != 0x83) busy = 1;
    switch (a) {
    case 0x8A: t = 0; run = sfr[0x88] & 0x10; break;
    case 0x8C: t = 0; hi = 1; run = sfr[0x88] & 0x10; break;
    case 0x8B: t = 1; run = sfr[0x88] & 0x40; break;
    case 0x8D: t = 1; hi = 1; run = sfr[0x88] & 0x40; break;
    case 0xD7: t = 2; run = sfr[0x8E] & 0x10; break;
    case 0xD6: t = 2; hi = 1; run = sfr[0x8E] & 0x10; break;
    case 0x88: irq0 = v >> 5 & 1; irq1 = v >> 7 & 1; break;
    case 0x89: if (v) fault("TMOD is not mode 0"); break;
    case 0x99:
        if (now < tx_end) fault("serial character sent before the last one ended");
        if (key_up && now - key_at > 500) fault("serial character sent while UP is pressed");
        if (rel[2] != 65536 - 576 || !(sfr[0x8E] & 0x10) || !(sfr[0x8E] & 1) || !(sfr[0x8E] & 4)) fault("serial port is not at 9600 baud");
        tx_end = now + 10 * 4 * 576;
        sfr[0x98] &= (u8)~2;
        if (!tx_n) tx_mark = rtc_time();
        if (tx_print) putchar(v); else if (tx_n < sizeof tx - 1) { tx[tx_n++] = (char)v; tx[tx_n] = 0; }
        v = 0;
        break;
    case 0xC1: if (v & 0x10) { if (wdt_clear > reset_at + MS && now - wdt_clear > max_gap) max_gap = now - wdt_clear; wdt_clear = now; } break;
    case 0xBC: {
        int start = is8g ? 0x40 : 0x08, ch = v & (is8g ? 15 : 7);
        if (v & start) {
            int r = ch == (is8g ? 6 : 4) ? adc_temp : ch == (is8g ? 7 : 5) ? (ldr_on ? ldr_read() : adc_light) : -1;
            if (is8g && ch == 15) { adc_done = now + 1000; sfr[0xBD] = 0; sfr[0xBE] = 243; v &= 0x9F; break; }
            if (r < 0) { fault("ADC channel is not a sensor"); r = 0; }
            if (!(v & 0x80)) fault("ADC started without power");
            if (!(sfr[0x91] >> (ch) & 1)) fault("ADC pin is not an input");
            adc_done = now + 1000;
            if (is8g) {
                if (!(sfr[0xDE] & 0x20)) fault("ADC result expected right-aligned");
                sfr[0xBD] = (u8)(r >> 8); sfr[0xBE] = (u8)r;
            } else {
                if (!(sfr[0x9D] >> ch & 1)) fault("P1ASF not set for the ADC pin");
                sfr[0xBD] = (u8)(r >> 2); sfr[0xBE] = r & 3;
            }
        } else {
            adc_done = 0;
        }
        v &= (u8)~(start | (is8g ? 0x20 : 0x10));
        break;
    }
    }
    if (t >= 0) {
        rel[t] = hi ? (u16)((rel[t] & 0xFF) | v << 8) : (u16)((rel[t] & 0xFF00) | v);
        if (!run) cnt[t] = rel[t];
    }
    sfr[a] = v;
    if (a == 0x81 && v > max_sp) max_sp = v;
    if (a == 0x90 || a == 0xB0 || a == 0xC8 || a == 0x91 || a == 0xB1 || a == 0xC9) {
        display_pins();
        rtc_pins();
        buzzer_pins();
        i2c_pins();
    }
}

/* ------------------------------------------------------------------ 8051 core */
static u8 rd(u8 a) { return a < 0x80 ? iram[a] : sfr_read(a, 0); }
static u8 rdm(u8 a) { return a < 0x80 ? iram[a] : sfr_read(a, 1); }
static void wr(u8 a, u8 v) { if (a < 0x80) iram[a] = v; else sfr_write(a, v); }
static u8 ba(u8 b) { return b < 0x80 ? (u8)(0x20 + (b >> 3)) : (u8)(b & 0xF8); }
static int rb(u8 b) { if (b == 0xB1 && now < tx_end) fault("UP button read while the serial port uses its pin"); return rd(ba(b)) >> (b & 7) & 1; }
static int rbm(u8 b) { return rdm(ba(b)) >> (b & 7) & 1; }
static void wb(u8 b, int v)
{
    u8 x = rdm(ba(b));
    wr(ba(b), v ? (u8)(x | 1 << (b & 7)) : (u8)(x & ~(1 << (b & 7))));
}
static void push(u8 v)
{
    if (SP == 0xFF) fault("stack overflow");
    SP++;
    if (SP > max_sp) max_sp = SP;
    iram[SP] = v;
}
static u8 pop(void) { return iram[SP--]; }
static u8 xrd(unsigned a) { if (a >= xram_size) { fault("XRAM read out of range"); return 0; } return xram[a]; }
static void xwr(unsigned a, u8 v) { busy = 1; if (a >= 0xFE00 && sfr[0xBA] & 0x80) return; if (a >= xram_size) fault("XRAM write out of range"); else xram[a] = v; }
static u8 fetch(void) { return code[pc++]; }
static int cy(void) { return PSW >> 7; }
static void setcy(int c) { PSW = (u8)((PSW & 0x7F) | (c ? 0x80 : 0)); }
static void jrel(u8 r) { pc = (u16)(pc + (int8_t)r); }

static void add(u8 v, int c)
{
    int r = ACC + v + c, h = (ACC & 15) + (v & 15) + c, o = (int8_t)ACC + (int8_t)v + c;
    PSW = (u8)((PSW & 0x3B) | (r > 255 ? 0x80 : 0) | (h > 15 ? 0x40 : 0) | (o < -128 || o > 127 ? 4 : 0));
    ACC = (u8)r;
}
static void subb(u8 v)
{
    int c = cy(), r = ACC - v - c, h = (ACC & 15) - (v & 15) - c, o = (int8_t)ACC - (int8_t)v - c;
    PSW = (u8)((PSW & 0x3B) | (r < 0 ? 0x80 : 0) | (h < 0 ? 0x40 : 0) | (o < -128 || o > 127 ? 4 : 0));
    ACC = (u8)r;
}
static void cjne(u8 a, u8 b) { u8 r = fetch(); setcy(a < b); if (a != b) jrel(r); }

/* Executes one instruction and returns its approximate cycle count. */
static int step(void)
{
    u16 at = pc;
    if (at >= code_end) { fault("execution outside the program"); exit(1); }
    u8 op = fetch(), lo = op & 15, a, v;
    u8 *R = &iram[PSW & 0x18];
    int cyc = 1;

    if ((op & 0x1F) == 0x01 || (op & 0x1F) == 0x11) {          /* AJMP, ACALL */
        a = fetch();
        u16 t = (u16)((pc & 0xF800) | (op >> 5) << 8 | a);
        if (op & 0x10) { push((u8)pc); push((u8)(pc >> 8)); }
        pc = t;
        return 3;
    }
    if (lo >= 4 && op != 0x84 && op != 0xA4 && op != 0xD4 && op != 0xC4 && op != 0xE4 && op != 0xF4 &&
        op != 0xA5 && op != 0xD5 && op != 0xB4 && op != 0xB5 && lo != 4) {
        /* register, direct and indirect forms share one decoding */
        int ind = lo == 6 || lo == 7, dir = lo == 5;
        u8 *cell = ind ? &iram[R[lo - 6]] : &R[lo - 8];
        u8 d = 0;
#define GET() (dir ? rd(d = fetch()) : *cell)
        switch (op >> 4) {
        case 0x0: if (dir) { d = fetch(); wr(d, (u8)(rdm(d) + 1)); } else ++*cell; return 1;
        case 0x1: if (dir) { d = fetch(); wr(d, (u8)(rdm(d) - 1)); } else --*cell; return 1;
        case 0x2: add(GET(), 0); return 1;
        case 0x3: add(GET(), cy()); return 1;
        case 0x4: ACC |= GET(); return 1;
        case 0x5: ACC &= GET(); return 1;
        case 0x6: ACC ^= GET(); return 1;
        case 0x7: if (dir) { d = fetch(); wr(d, fetch()); } else *cell = fetch(); return 1;
        case 0x8: if (dir) { v = rd(fetch()); wr(fetch(), v); } else wr(fetch(), *cell); return 2;
        case 0x9: subb(GET()); return 1;
        case 0xA: *cell = rd(fetch()); return 1;
        case 0xB: v = fetch(); cjne(*cell, v); return 3;
        case 0xC: if (dir) { d = fetch(); v = rdm(d); wr(d, ACC); ACC = v; } else { v = *cell; *cell = ACC; ACC = v; } return 1;
        case 0xD:
            if (ind) { v = *cell; *cell = (u8)((v & 0xF0) | (ACC & 15)); ACC = (u8)((ACC & 0xF0) | (v & 15)); return 1; }
            v = fetch(); if (--*cell) jrel(v); return 3;
        case 0xE: ACC = GET(); return 1;
        case 0xF: if (dir) wr(fetch(), ACC); else *cell = ACC; return 1;
        }
    }
    switch (op) {
    case 0x00: break;
    case 0x02: v = fetch(); a = fetch(); pc = (u16)(v << 8 | a); cyc = 3; break;
    case 0x12: v = fetch(); a = fetch(); push((u8)pc); push((u8)(pc >> 8)); pc = (u16)(v << 8 | a); cyc = 3; break;
    case 0x22: v = pop(); a = pop(); pc = (u16)(v << 8 | a); cyc = 3; break;
    case 0x32: v = pop(); a = pop(); pc = (u16)(v << 8 | a); in_service &= in_service & 2 ? 1 : 0; cyc = 3; break;
    case 0x03: ACC = (u8)(ACC >> 1 | ACC << 7); break;
    case 0x13: v = ACC & 1; ACC = (u8)(ACC >> 1 | cy() << 7); setcy(v); break;
    case 0x23: ACC = (u8)(ACC << 1 | ACC >> 7); break;
    case 0x33: v = ACC >> 7; ACC = (u8)(ACC << 1 | cy()); setcy(v); break;
    case 0x04: ACC++; break;
    case 0x14: ACC--; break;
    case 0x24: add(fetch(), 0); break;
    case 0x34: add(fetch(), cy()); break;
    case 0x44: ACC |= fetch(); break;
    case 0x54: ACC &= fetch(); break;
    case 0x64: ACC ^= fetch(); break;
    case 0x74: ACC = fetch(); break;
    case 0x84: PSW &= 0x7B; if (B_) { v = ACC / B_; B_ = ACC % B_; ACC = v; } else { PSW |= 4; fault("division by zero"); } cyc = 6; break;
    case 0x94: subb(fetch()); break;
    case 0xA4: { unsigned m = ACC * B_; ACC = (u8)m; B_ = (u8)(m >> 8); PSW = (u8)((PSW & 0x7B) | (m > 255 ? 4 : 0)); cyc = 2; break; }
    case 0xB4: v = fetch(); cjne(ACC, v); cyc = 3; break;
    case 0xB5: v = rd(fetch()); cjne(ACC, v); cyc = 3; break;
    case 0xC4: ACC = (u8)(ACC << 4 | ACC >> 4); break;
    case 0xD4: { int x = ACC; if ((x & 15) > 9 || PSW & 0x40) x += 6; if (x > 0xFF) setcy(1); if ((x >> 4 & 31) > 9 || cy()) x += 0x60; if (x > 0xFF) setcy(1); ACC = (u8)x; break; }
    case 0xD5: a = fetch(); v = fetch(); { u8 x = (u8)(rdm(a) - 1); wr(a, x); if (x) jrel(v); } cyc = 3; break;
    case 0xE4: ACC = 0; break;
    case 0xF4: ACC = (u8)~ACC; break;
    case 0x10: a = fetch(); v = fetch(); if (rbm(a)) { wb(a, 0); jrel(v); } cyc = 3; break;
    case 0x20: a = fetch(); v = fetch(); if (rb(a)) jrel(v); cyc = 3; break;
    case 0x30: a = fetch(); v = fetch(); if (!rb(a)) jrel(v); cyc = 3; break;
    case 0x40: v = fetch(); if (cy()) jrel(v); cyc = 2; break;
    case 0x50: v = fetch(); if (!cy()) jrel(v); cyc = 2; break;
    case 0x60: v = fetch(); if (!ACC) jrel(v); cyc = 2; break;
    case 0x70: v = fetch(); if (ACC) jrel(v); cyc = 2; break;
    case 0x80: v = fetch(); jrel(v); cyc = 3; break;
    case 0x90: DPH = fetch(); DPL = fetch(); break;
    case 0xA3: if (!++DPL) DPH++; break;
    case 0x42: a = fetch(); wr(a, rdm(a) | ACC); break;
    case 0x43: a = fetch(); v = fetch(); wr(a, rdm(a) | v); break;
    case 0x52: a = fetch(); wr(a, rdm(a) & ACC); break;
    case 0x53: a = fetch(); v = fetch(); wr(a, rdm(a) & v); break;
    case 0x62: a = fetch(); wr(a, rdm(a) ^ ACC); break;
    case 0x63: a = fetch(); v = fetch(); wr(a, rdm(a) ^ v); break;
    case 0x72: setcy(cy() | rb(fetch())); break;
    case 0x82: setcy(cy() & rb(fetch())); break;
    case 0xA0: setcy(cy() | !rb(fetch())); break;
    case 0xB0: setcy(cy() & !rb(fetch())); break;
    case 0x92: wb(fetch(), cy()); break;
    case 0xA2: setcy(rb(fetch())); break;
    case 0xB2: a = fetch(); wb(a, !rbm(a)); break;
    case 0xB3: setcy(!cy()); break;
    case 0xC2: wb(fetch(), 0); break;
    case 0xC3: setcy(0); break;
    case 0xD2: wb(fetch(), 1); break;
    case 0xD3: setcy(1); break;
    case 0x73: pc = (u16)((DPH << 8 | DPL) + ACC); cyc = 4; break;
    case 0x83: ACC = code[(u16)(pc + ACC)]; cyc = 4; break;
    case 0x93: ACC = code[(u16)((DPH << 8 | DPL) + ACC)]; cyc = 4; break;
    case 0xC0: push(rd(fetch())); break;
    case 0xD0: a = fetch(); wr(a, pop()); break;
    case 0xE0: ACC = xrd((unsigned)(DPH << 8 | DPL)); cyc = 2; break;
    case 0xF0: xwr((unsigned)(DPH << 8 | DPL), ACC); cyc = 2; break;
    case 0xE2: case 0xE3: ACC = xrd((unsigned)(sfr[0xA0] << 8 | R[op & 1])); cyc = 2; break;
    case 0xF2: case 0xF3: xwr((unsigned)(sfr[0xA0] << 8 | R[op & 1]), ACC); cyc = 2; break;
    default: printf("  FAULT: illegal opcode %02X at %04X\n", op, at); exit(1);
    }
    return cyc;
}

static int irq(int *flag, int enabled, u16 vector, int high)
{
    if (!*flag || !enabled || !(sfr[0xA8] & 0x80) || in_service >= (high ? 2 : 1))
        return 0;
    *flag = 0;
    busy = 1;
    in_service |= high ? 2 : 1;
    push((u8)pc);
    push((u8)(pc >> 8));
    pc = vector;
    return 1;
}

static void timer(int t, int on, int oneT, int cycles, int *flag)
{
    static int pre[3];
    if (!on) return;
    if (!oneT) { pre[t] += cycles; cycles = pre[t] / 12; pre[t] %= 12; }
    uint32_t c = cnt[t] + (uint32_t)cycles;
    if (c > 0xFFFF) { c = c - 0x10000 + rel[t]; *flag = 1; }
    cnt[t] = (u16)c;
}

/* Most of the time the firmware waits in a loop. When the CPU comes back to the same instruction with
   the same registers and memory, and did nothing else meanwhile (busy), it will repeat that until a
   timer, the ADC, the serial port or the test intervenes. skip() jumps over the whole rounds before
   that, so the results are exactly the same as without it (NOSKIP=1 turns it off). */
static u64 timer_left(int t, int on, int oneT, int flag, int enabled)
{
    if (!on || (flag && !enabled)) return ~0ULL;         /* another overflow changes nothing */
    return oneT ? 0x10000u - cnt[t] : 0;
}

static void timer_skip(int t, int on, u64 cycles)
{
    if (!on) return;
    u64 c = cnt[t] + cycles;
    if (c > 0xFFFF) c = rel[t] + (c - 0x10000) % (0x10000u - rel[t]);
    cnt[t] = (u16)c;
}

static void skip(u64 end)
{
    static u8 old_iram[256], old_sfr[256];
    static u16 old_pc;
    static u64 old_now;
    static int steps, wait = 64;

    /* Something ended during this round: the next one may see it and differ. */
    if ((adc_done > old_now && adc_done <= now) || (tx_end > old_now && tx_end <= now)) busy = 1;
    if (pc == old_pc && !busy && steps < wait && !memcmp(iram, old_iram, 256) && !memcmp(sfr, old_sfr, 256)) {
        int on0 = sfr[0x88] & 0x10, on1 = sfr[0x88] & 0x40, on2 = sfr[0x8E] & 0x10;
        int ea = sfr[0xA8] & 0x80;
        u64 period = now - old_now, left = end - now, x;
        if ((x = timer_left(0, on0, sfr[0x8E] & 0x80, irq0, ea && sfr[0xA8] & 2)) < left) left = x;
        if ((x = timer_left(1, on1, sfr[0x8E] & 0x40, irq1, ea && sfr[0xA8] & 8)) < left) left = x;
        if ((x = timer_left(2, on2, sfr[0x8E] & 0x04, irq2, ea && sfr[0xAF] & 4)) < left) left = x;
        if (on2 && !(sfr[0x8E] & 0x04)) left = 0;
        if (adc_done > now && adc_done - now < left) left = adc_done - now;
        if (tx_end > now && tx_end - now < left) left = tx_end - now;
        if (sfr[0xC1] & 0x20 && (x = wdt_clear + FOSC * 45 / 10) && (x > now ? x - now : 0) < left) left = x > now ? x - now : 0;
        if (left > 2 * period) {
            x = (left / period - 1) * period;
            timer_skip(0, on0, x); timer_skip(1, on1, x); timer_skip(2, on2, x);
            now += x;
        }
        steps = 1000;
        return;
    }
    if (++steps >= wait) {               /* remember this moment; try short loops first, then longer ones */
        wait = wait >= 256 ? 8 : wait * 2;
        memcpy(old_iram, iram, 256);
        memcpy(old_sfr, sfr, 256);
        old_pc = pc; old_now = now; steps = 0; busy = 0;
    }
}

static void run_until(u64 end)
{
    static int noskip = -1;
    if (noskip < 0) noskip = getenv("NOSKIP") != NULL;
    busy = 1;                            /* the test may have changed an input */
    while (now < end) {
        if (!noskip) skip(end);
        int c = step();
        now += (u64)c;
        PSW = (u8)((PSW & 0xFE) | __builtin_parity(ACC));
        timer(0, sfr[0x88] & 0x10, sfr[0x8E] & 0x80, c, &irq0);
        timer(1, sfr[0x88] & 0x40, sfr[0x8E] & 0x40, c, &irq1);
        timer(2, sfr[0x8E] & 0x10, sfr[0x8E] & 0x04, c, &irq2);
        if (!irq(&irq1, sfr[0xA8] & 8, 0x1B, sfr[0xB8] & 8) &&
            !irq(&irq0, sfr[0xA8] & 2, 0x0B, sfr[0xB8] & 2))
            irq(&irq2, sfr[0xAF] & 4, 0x63, 0);
        if ((sfr[0xC1] & 0x20) && now - wdt_clear > FOSC * 45 / 10) { fault("watchdog timeout"); wdt_clear = now; }
    }
    rtc_run();
}
static void run_ms(unsigned ms) { run_until(now + ms * MS); }

static void reset_mcu(void)                /* power-on; the RTC keeps running */
{
    display_account();
    p_en = 0;                              /* the display lost power too */
    memset(iram, 0xA5, sizeof iram);       /* RAM contents are not guaranteed */
    memset(xram, 0xA5, sizeof xram);
    memset(sfr, 0, sizeof sfr);
    sfr[0x90] = sfr[0xB0] = sfr[0xC8] = 0xFF;
    if (is8g) { sfr[0x91] = 0xFF; sfr[0xB1] = 0xFC; sfr[0xC9] = 0xFF; }
    sfr[0x8E] = 1;
    SP = 7;
    pc = 0;
    in_service = irq0 = irq1 = irq2 = 0;
    memset(cnt, 0, sizeof cnt);
    memset(rel, 0, sizeof rel);
    adc_done = 0;
    wdt_clear = reset_at = now;
    display_pins(); rtc_pins(); buzzer_pins();
}

static void load_hex(const char *name)
{
    char line[600];
    FILE *f = fopen(name, "r");
    if (!f) { perror(name); exit(2); }
    memset(code, 0xFF, sizeof code);
    while (fgets(line, sizeof line, f)) {
        unsigned n, ad, ty, b;
        if (sscanf(line, ":%2x%4x%2x", &n, &ad, &ty) != 3 || ty) continue;
        for (unsigned i = 0; i < n; i++) {
            sscanf(line + 9 + 2 * i, "%2x", &b);
            code[ad + i] = (u8)b;
            if (ad + i >= code_end) code_end = ad + i + 1;
        }
    }
    fclose(f);
}

/* ------------------------------------------------------------------ test helpers */
static u8 seen_seg[4], seen_rgb[4];
static int level;                          /* brightness 1..3 */
static double duty;                        /* mean lit share of the lit digits' slots */

static char glyph(u8 s)
{
    if (s == 0x50) return 'r';
    static const struct { u8 s; char c; } g[] = {
        {0x3F,'0'},{0x06,'1'},{0x5B,'2'},{0x4F,'3'},{0x66,'4'},{0x6D,'5'},{0x7D,'6'},{0x07,'7'},
        {0x7F,'8'},{0x6F,'9'},{0,' '},{0x40,'-'},{0x77,'A'},{0x39,'C'},{0x5E,'d'},{0x79,'E'},
        {0x71,'F'},{0x76,'H'},{0x38,'L'},{0x37,'N'},{0x5C,'o'},{0x73,'P'},{0x3E,'U'},{0x78,'t'},{0x7C,'b'},{0x3D,'G'} };
    for (unsigned i = 0; i < sizeof g / sizeof *g; i++)
        if (g[i].s == s) return g[i].c;
    return '?';
}

static int tm(void) { return !strcmp(i2c_dev, "tm1650"); }

/* Text form: p = PM, then digits with ':' colon and '~' dash after digit 2, '*' = degree dot. */
static const char *screen(void)
{
    static char t[16];
    char *q = t;
    int n = 0;
    u64 sum = 0;

    if (tm()) {
        run_ms(12);
        for (int d = 0; d < 4; d++) seen_seg[d] = i_ctl & 1 ? i_disp[d] : 0;
        n = i_ctl >> 4 & 7;
        level = n == 1 ? 1 : n == 0 ? 3 : 2;
        if (i_ctl & 8) fault("TM1650 set to 7-segment mode: dots are lost");
        goto text;
    }
    display_account();
    memset(lit, 0, sizeof lit);
    run_ms(8);
    display_account();
    for (int d = 0; d < 4; d++) {
        u8 r = 0, g = 0, b = 0;
        u64 most = 0;
        for (int i = 0; i < 8; i++) {
            if (lit[d][i]) r |= (u8)(1 << i);
            if (lit[d][i + 8]) g |= (u8)(1 << i);
            if (lit[d][i + 16]) b |= (u8)(1 << i);
        }
        for (int i = 0; i < 24; i++) if (lit[d][i] > most) most = lit[d][i];
        if (most) { sum += most; n++; }
        seen_seg[d] = r | g | b;
        seen_rgb[d] = (u8)((r ? 1 : 0) | (g ? 2 : 0) | (b ? 4 : 0));
        if ((r && r != seen_seg[d]) || (g && g != seen_seg[d]) || (b && b != seen_seg[d]))
            seen_rgb[d] = 0xFF;            /* mixed frame */
    }
    duty = n ? (double)sum / n / (2 * MS) : 0;
    level = duty > 0.8 ? 3 : duty > 0.1 && duty < 0.3 ? 2 : duty > 0.01 && duty < 0.08 ? 1 : 0;
text:
    if (seen_seg[0] & 0x80) *q++ = 'p';
    *q++ = glyph(seen_seg[0] & 0x7F);
    *q++ = glyph(seen_seg[1] & 0x7F);
    if (seen_seg[1] & 0x80) *q++ = ':';
    if (seen_seg[2] & 0x80) *q++ = '~';
    *q++ = glyph(seen_seg[2] & 0x7F);
    if (seen_seg[3] & 0x80) *q++ = '*';
    *q++ = glyph(seen_seg[3] & 0x7F);
    *q = 0;
    return t;
}

static void ok(int cond, const char *what)
{
    checks++;
    if (!cond) { failures++; printf("  FAIL at %.3f s: %s\n", (double)now / FOSC, what); }
}

/* Waits until the screen shows want. */
static void expect_in(const char *want, unsigned ms)
{
    u64 end = now + ms * MS;
    char last[16];
    checks++;
    do {
        strcpy(last, screen());
        if (!strcmp(last, want)) return;
    } while (now < end);
    failures++;
    printf("  FAIL at %.3f s: expected \"%s\", screen shows \"%s\"\n", (double)now / FOSC, want, last);
}
static void expect(const char *want) { expect_in(want, 1300); }

static void press(int set, int up, unsigned ms)
{
    key_at = now;
    key_set = set; key_up = up; run_ms(ms);
    key_set = key_up = 0; run_ms(80);
}
static void tap_set(void) { press(1, 0, 80); }
static void tap_up(int n) { while (n--) press(0, 1, 80); }
/* Step numbers are for one alarm. The single-colour clock has no step 17 (dC). */
static int voice;
static int has_t0(void) { return is8g && !voice; }     /* one more step, before the next */
static int has_dst(void) { return !voice; }            /* and this one, before dP */
static void to_step(int n) { press(1, 0, 3100); if (tm() && n > 17) n--; while (n--) tap_set(); }
static void finish(void) { run_ms(15300); }            /* leave the menu by timeout */

static void set_rtc(int y, int mo, int d, int h, int m, int s)
{
    rtc_run();
    rt[0] = tobcd(s); rt[1] = tobcd(m); rt[2] = tobcd(h);
    rt[3] = tobcd(d); rt[4] = tobcd(mo); rt[6] = tobcd(y);
    sec_t = now;
}
static int is_time(int y, int mo, int d, int h, int m)
{
    rtc_run();
    return bcd(rt[6]) == y && bcd(rt[4]) == mo && bcd(rt[3]) == d && bcd(rt[2]) == h && bcd(rt[1]) == m;
}
static int heard(unsigned ms)              /* highest tone heard during ms */
{
    int best = 0;
    for (unsigned i = 0; i < ms / 5; i++) { run_ms(5); int f = tone_hz(); if (f > best && f < 10000) best = f; }
    return best;
}
/* Speech is a 19.2 kHz carrier. Returns the ms spoken; stops after 100 ms without it. */
static int spoken(unsigned max_ms)
{
    int n = 0, quiet = 0;
    for (unsigned i = 0; i < max_ms && quiet < 100; i++) {
        run_ms(1);
        if (tone_hz() > 15000) { n++; quiet = 0; } else quiet++;
    }
    return n;
}
static int near(int f, int want) { return abs(f - want) <= want / 100 + 1; }
static void set_temp(double c)
{
    double r = exp(3950 * (1 / (c + 273.15) - 1 / 298.15));
    adc_temp = (int)lround(1023 * r / (r + 1));
}
static void fix_sum(void)
{
    u8 c = 0x5A;
    for (int k = 0; k < 30; k++) c = (u8)((u8)(c << 1 | c >> 7) ^ rram[k]);
    rram[30] = c;
}

/* The defaults have every alarm and the hourly beep off. Most tests start from alarm 1 on (8:00) and the
   hourly beep from 7 to 21, as a user would set them: written to the battery RAM, then a restart. */
static void fixture(void)
{
    rram[2] = 7; rram[3] = 21; rram[5] |= 0x20; fix_sum();
    reset_mcu(); run_ms(300);
}
static int quiet_defaults(void) { return rram[2] == rram[3] && !(rram[5] & 0x20); }

static void factory(void)                  /* SET+UP, then jump to an hour without alarms */
{
    press(1, 1, 4000);                     /* armed after 3 s: a margin */
    run_ms(300);
    ok(quiet_defaults(), "factory reset: alarms and hourly beep off");
    fixture();
    set_rtc(19, 1, 1, 12, 34, 0);
    run_ms(300);
}
static void title(const char *t) { printf("- %s\n", t); }

/* ------------------------------------------------------------------ scenarios */

/* The time of the clock chip in seconds, to the fraction */
#include <time.h>
static double rtc_time(void)
{
    rtc_run();
    struct tm t = { .tm_year = 100 + bcd(rt[6]), .tm_mon = bcd(rt[4]) - 1, .tm_mday = bcd(rt[3]),
        .tm_hour = bcd(rt[2]), .tm_min = bcd(rt[1]), .tm_sec = bcd(rt[0] & 0x7F) };
    return (double)timegm(&t) + (double)(int64_t)(now - sec_t) / FOSC;
}
static void set_rtc_time(double s)
{
    time_t w = (time_t)floor(s); struct tm t = *gmtime(&w);
    set_rtc(t.tm_year - 100, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    sec_t = now - (u64)((s - floor(s)) * FOSC);
}
/* Runs past 05:00:30 and checks how far the clock was moved */
static void correction(double want, const char *what)
{
    set_rtc(26, 12, 14, 6, 0, 0); run_ms(300);           /* a new night: it corrects only once */
    set_rtc(26, 12, 15, 5, 0, 28); run_ms(300);
    double t0 = rtc_time(); u64 n0 = now;
    run_ms(14500);
    double moved = rtc_time() - t0 - (double)(now - n0) / FOSC;
    /* with TCOMP (STC8G, no voice) it watches the chip closely: to about 1 ms; otherwise in 10 ms steps */
    double within = is8g && !voice ? 0.002 : 0.0125;
    ok(fabs(moved - want) < within, what);
    if (fabs(moved - want) >= within || getenv("SHOW_CORR")) printf("  moved %.4f s, want %.2f\n", moved, want);
}
static void light_tests(int traditional);

static void classic_tests(void)
{
    static const char *menu[] = {
        "2019", " 1~01", " 1~01", "12:34", "12:34", "24H ", " 7~21", " 7~21",
        "AL~ 1", "oN:A1", " 8:00", " 8:00",
        "oN: E", "oN~ L", " L~3 ", " 25*C", "   *C", "dC~ 3", "dU~ 1", " 0:0d", " 0:00", "dP~ 4" };
    char b[32];

    title("first start: invalid RAM and a stopped RTC give the defaults");
    memset(rram, 0x77, sizeof rram);
    rt[0] = 0x80; rt[7] = 0x80; rt[8] = 0xA5;
    set_temp(25);
    adc_light = 100;
    reset_mcu();
    run_ms(200);
    expect(" 7:59");
    ok(rt[8] == 0, "trickle charger is off");
    ok(quiet_defaults(), "alarms and hourly beep off by default");
    ok(heard(12000) == 0, "so 8:00 is silent");
    set_rtc(19, 1, 1, 8, 59, 58); ok(heard(4000) == 0, "and 9:00 too");
    fixture(); set_rtc(19, 1, 1, 7, 59, 50); run_ms(200);
    ok(heard(8000) == 0, "silent before 8:00");
    ok(near(heard(2500), 1319), "alarm A1 plays Fur Elise at 8:00");
    ok(heard(55000) > 0, "alarm still playing after 55 s");
    run_ms(5000);
    ok(heard(2000) == 0, "alarm ends after 60 s");

    title("a key silences the alarm and does nothing else");
    set_rtc(19, 1, 1, 7, 59, 58);
    ok(heard(4000) > 0, "alarm plays");
    press(1, 0, 4000);
    ok(heard(1000) == 0, "alarm stopped");
    expect(" 8:00");

    title("hourly report");
    set_rtc(19, 1, 1, 8, 59, 58);
    ok(near(heard(4000), 2000), "beep at 9:00");
    ok(heard(3000) == 0, "only a short beep");
    set_rtc(19, 1, 1, 20, 59, 58);  ok(heard(4000) > 0, "beep at 21:00");
    set_rtc(19, 1, 1, 21, 59, 58);  ok(heard(4000) == 0, "no beep at 22:00");
    set_rtc(19, 1, 2, 6, 59, 58);   ok(heard(4000) > 0, "beep at 7:00");

    title("page cycle of dP-4");
    factory();
    expect_in(" 25*C", 11000);
    expect_in(" 1~01", 3500);
    expect_in(" -2-", 3500);               /* 2019-01-01 was a Tuesday */
    expect_in("12:34", 4500);

    title("menu: every step in order, with the defaults");
    factory();
    press(1, 0, 3100);
    for (int i = 0; i < 21; i++) { if (tm() && i == 17) continue; expect(menu[i]); tap_set(); if (i == 20 && has_t0()) { expect("-- t"); tap_set(); } if (i == 20 && has_dst()) { expect("d5:--"); tap_set(); } }
    run_ms(16000);
    ok(strchr(screen(), 'd') == NULL, "menu left after the last press");
    factory();
    press(0, 1, 3100);
    expect("24H ");
    finish();

    title("selected value flashes");
    factory();
    to_step(0);
    expect("2019"); expect("20  "); expect("2019");

    title("clock setting, leap day, day clamp and 15 s timeout");
    set_rtc(23, 2, 28, 23, 10, 30);
    run_ms(200);
    tap_up(1); tap_set();                  /* 2024, month */
    tap_set(); tap_up(1);                  /* day 29 */
    ok(is_time(24, 2, 29, 23, 10), "29 February 2024 accepted");
    tap_up(1);
    ok(is_time(24, 2, 1, 23, 10), "day wraps after 29");
    set_rtc(24, 1, 31, 23, 10, 30);
    finish();
    to_step(1); tap_up(1);
    ok(is_time(24, 2, 29, 23, 10), "31 January becomes 29 February");
    tap_set(); tap_set(); tap_up(1);
    ok(is_time(24, 2, 29, 0, 10) && bcd(rt[0]) < 2, "hour wraps and seconds restart");
    finish(); expect(" 0:10");

    title("settings survive a power cut");
    factory();
    to_step(5); tap_up(1); expect("12H ");
    finish();
    reset_mcu(); run_ms(300);
    set_rtc(19, 1, 1, 0, 5, 0);   expect("12:05");
    set_rtc(19, 1, 1, 12, 5, 0);  expect("p12:05");
    set_rtc(19, 1, 1, 13, 5, 0);  expect("p 1:05");

    title("alarms: second alarm, other tune, weekdays only");
    factory();
    to_step(8); tap_up(1); expect("AL~ 2");
    tap_set(); tap_up(1); expect("--:A1");
    tap_set(); tap_set(); tap_set(); tap_up(1); expect("oN:A2");
    tap_set(); tap_up(1); tap_set(); tap_up(5); expect(" 9:05");
    tap_set(); tap_up(1); expect("--: E");
    for (int i = tm(); i < 6; i++) tap_set();
    tap_up(1); expect("dU~ 2");
    finish();
    set_rtc(26, 12, 18, 9, 4, 58);  ok(near(heard(4000), 784), "Friday: Ode to Joy");
    tap_up(1);
    set_rtc(26, 12, 19, 9, 4, 58);  ok(heard(4000) == 0, "Saturday: silent");
    set_rtc(26, 12, 20, 9, 4, 58);  ok(heard(4000) == 0, "Sunday: silent");
    set_rtc(26, 12, 21, 9, 4, 58);  ok(heard(4000) > 0, "Monday: plays");
    tap_up(1);
    set_rtc(26, 12, 21, 7, 59, 58); ok(near(heard(4000), 2000), "A1 is off, only the hourly beep");
    to_step(8); tap_up(4); expect("AL~ 1"); finish();
    set_rtc(26, 12, 21, 9, 4, 58);  ok(heard(4000) == 0, "A2 is silent when only one alarm is in use");

    title("five alarms");
    factory();
    to_step(8); tap_up(4); expect("AL~ 5");
    for (int i = 0; i < 13; i++) tap_set();
    expect("--:A5"); tap_up(1); expect("oN:A5");
    tap_set(); tap_up(2); expect("10:00"); tap_set(); tap_up(7); expect("10:07");
    tap_set(); expect("oN: E"); finish();
    reset_mcu(); run_ms(500);
    set_rtc(26, 12, 21, 10, 6, 58); ok(near(heard(3000), 1319), "A5 plays, also after a power cut");
    tap_up(1);

    title("melodies: preview and alarm");
    static const int top[9] = { 1319, 784, 1175, 880, 1175, 880, 2000, 2000, 1319 };
    factory();
    to_step(18); expect("dU~ 1"); ok(heard(500) == 0, "no sound before UP");
    for (int i = 2; i <= 10; i++) {
        int n = (i - 1) % 9;
        tap_up(1);
        snprintf(b, sizeof b, "dU~ %d", n + 1); expect(b);
        ok(near(heard(9000), top[n]), "preview plays the selected melody");
    }
    tap_up(7); expect("dU~ 8"); run_ms(1500);
    ok(heard(3000) == 0, "preview plays once");
    tap_up(8); expect("dU~ 7"); tap_set();
    ok(heard(1000) == 0, "leaving the step stops the preview");
    finish();
    set_rtc(26, 12, 21, 7, 59, 58); run_ms(20000);
    ok(near(heard(2000), 2000), "four beeps repeat as the alarm");
    tap_up(1);

    title("temperature");
    factory();
    to_step(15);
    for (int c = -39; c <= 84; c += 3) {
        int lo = c - 1, hit = 0;
        set_temp(c);
        press(0, 0, 8000); tap_up(19);     /* 19 steps = full circle, keeps the menu open */
        for (int k = 0; k < 60 && !hit; k++) {
            const char *s = screen();
            for (int t = lo; t <= c + 1; t++) {
                snprintf(b, sizeof b, "%3d*C", t);
                if (t < 0 && t > -10) snprintf(b, sizeof b, " -%d*C", -t);
                if (!strcmp(s, b)) hit = 1;
            }
        }
        if (!hit) printf("  at %d C the screen shows \"%s\"\n", c, screen());
        ok(hit, "temperature within 1 C");
    }
    set_temp(25); run_ms(14000);
    tap_up(1); expect(" 26*C");
    tap_up(9); expect(" 16*C");
    tap_up(9); tap_set(); tap_up(1); expect("   *F");
    finish();
    expect_in(" 77*F", 11000);

    title("brightness");
    factory();
    adc_light = 265;  run_ms(6000); screen(); ok(level == 3, "lit room: high");
    adc_light = 450;  run_ms(6000); screen(); ok(level == 2, "dim room: medium");
    adc_light = 1000; run_ms(6000); screen(); ok(level == 1, "dark room: low");
    adc_light = 265;  run_ms(6000); screen(); ok(level == 3, "light back on: high");
    adc_light = 620;  run_ms(6000); screen(); ok(level == 1, "fairly dark room: low");
    adc_light = 1000; run_ms(2000);
    to_step(14); tap_up(1); expect(" L~3 ");
    finish();
    to_step(13); tap_up(1); expect("--~ L");
    tap_set(); run_ms(100); screen(); ok(level == 3, "fixed brightness 3 in the dark");
    tap_up(1); expect(" L~1 "); screen(); ok(level == 1, "fixed brightness 1");
    tap_up(2); finish();
    adc_light = 100;

    if (tm()) goto after_colours;
    title("colour modes");
    factory();
    screen(); { u8 c = seen_rgb[2]; int same = seen_rgb[1] == c; run_ms(2100); screen();
        ok(same && seen_rgb[2] != c, "dC-3: digits alike, changing"); }
    to_step(17); tap_up(1); expect("dC~ 4"); finish();
    set_rtc(19, 1, 1, 12, 34, 0); run_ms(300); screen();
    ok(seen_rgb[0] != seen_rgb[1] && seen_rgb[1] != seen_rgb[2] && seen_rgb[2] != seen_rgb[3], "dC-4: digits differ");
    to_step(17); tap_up(1); expect("dC~ 1");
    tap_set(); expect("12:34"); ok(seen_rgb[2] == 1, "time is red");
    tap_up(1); expect("12:34"); ok(seen_rgb[2] == 2, "time changed to green");
    tap_set(); expect(" 25*C"); ok(seen_rgb[2] == 2, "temperature is green");
    tap_set(); expect(" 1~01"); ok(seen_rgb[2] == 4, "date is blue");
    tap_set(); expect(" -2-"); ok(seen_rgb[2] == 3, "week is yellow");
    tap_set(); expect("dU~ 1");
    finish(); expect_in("12:34", 12000); ok(seen_rgb[2] == 2, "chosen time colour is used");
    to_step(17); tap_up(1); expect("dC~ 2");
    tap_set(); tap_up(2); expect("1234");
    ok(seen_rgb[0] == 3 && seen_rgb[1] == 2 && seen_rgb[2] == 4 && seen_rgb[3] == 3, "dC-2: colour per digit");
    finish();

after_colours:
    title("daily time correction");
    factory(); reset_mcu(); run_ms(1000);   /* the reset set the time: a restart makes the next corrections whole */
    to_step(19); expect(" 0:0d"); tap_up(6); expect(" 3:0d"); finish();
    correction(3.0, "3 seconds added");
    to_step(19); tap_up(1); expect(" 3:5d"); finish(); correction(3.5, "3.5 seconds added");
    to_step(19); tap_up(12); expect("-9:0d"); finish(); correction(-9.0, "9 seconds removed");
    to_step(19); tap_up(17); expect("-0:5d"); finish(); correction(-0.5, "half a second removed");
    to_step(19); tap_up(2); expect(" 0:5d"); finish(); correction(0.5, "half a second added");
    /* a value from make drift: -2.13 */
    to_step(19); tap_up(31); expect("-2:5d"); tap_set(); expect("-2:50"); expect("-2:  "); tap_up(37); expect("-2:13");
    finish(); correction(-2.13, "hundredths set with the buttons");
    to_step(19); expect("-2:1d"); tap_up(1); expect("-2:0d"); tap_up(4); expect(" 0:0d"); tap_set(); tap_up(1); expect(" 0:01"); finish();
    to_step(19); tap_up(18); expect(" 9:0d"); tap_set(); tap_up(1); expect("-9:00"); tap_up(5); expect("-8:95");
    press(1, 0, 80); finish(); to_step(19); expect("-9:0d"); finish();

    title("display modes and hourly report off");
    factory();
    to_step(6); tap_up(14); expect("21~21");
    for (int i = tm(); i < 15 + has_t0() + has_dst(); i++) tap_set();
    expect("dP~ 4"); tap_up(1); expect("dP~ 1"); tap_set();
    for (int i = 0; i < 40; i++) { const char *s = screen(); ok(s[0] == '1' && s[1] == '2', "only the time is shown"); run_ms(500); }
    set_rtc(19, 1, 1, 20, 59, 58); ok(heard(4000) == 0, "equal hours: no hourly report");

    title("reset with SET+UP");
    key_at = now; key_set = key_up = 1; run_ms(2800);
    ok(heard(50) == 0, "nothing before 3 s");
    run_ms(400);
    ok(heard(50) > 0, "buzzer sounds"); screen();
    ok((seen_seg[0] & seen_seg[1] & seen_seg[2] & seen_seg[3]) == 0xFF && (tm() || seen_rgb[0] == 7), "all segments lit white");
    key_set = key_up = 0; run_ms(100);
    ok(is_time(19, 1, 1, 7, 59) && heard(50) == 0, "07:59 on 2019-01-01, silent");
    ok(quiet_defaults() && heard(11000) == 0, "alarms off: 8:00 is silent");
    tap_set();
    to_step(21 + has_t0() + has_dst()); expect("dP~ 4");
}

/* ---- web/clock.html, src/light.c ---- */
/* Sends like the page on a 60 Hz screen: unit_frames per unit, sometimes a frame late */
static void flash_light(const unsigned char *iv, int unit_frames, double white, double black, int late_percent)
{
    u64 t = now;
    for (;; iv++) {
        u64 late = rand() % 100 < late_percent ? FOSC / 60 : 0;
        run_until(t + late); ldr_light(white);
        run_until(t + unit_frames * FOSC / 60); ldr_light(black);
        if (!*iv) break;
        t += (u64)(*iv * unit_frames) * FOSC / 60;
    }
}
static void light_begin(double black)
{
    ldr_on = 1; ldr_goal = ldr_g = ldr_steady(black); ldr_t = now;
    run_ms(1500);
}
static int ram_is(int at, const char *hex)
{
    for (; *hex; hex += 2, at++) { unsigned v; sscanf(hex, "%2x", &v); if (rram[at] != v) return 0; }
    return 1;
}

/* The time from the page when the clock is slow by that many seconds */
static void set_by_light(const unsigned char *iv, double slow)
{
    int v[8], units = 0;
    for (int i = 0; i < 8; i++) { v[i] = 0; for (int k = 0; k < 4; k++) v[i] = v[i] << 2 | (iv[9 + 4 * i + k] - 2); }
    struct tm t = { .tm_year = 100 + v[2], .tm_mon = v[3] - 1, .tm_mday = v[4], .tm_hour = v[5], .tm_min = v[6], .tm_sec = v[7] };
    double want = (double)timegm(&t);
    for (const unsigned char *p = iv; *p; p++) units += *p;
    set_rtc_time(want - slow - units * 4 / 60.0 - 0.5); run_ms(500);
    flash_light(iv, 4, 200, 2, 0);
    double e = rtc_time() - want - 1 / 15.0;         /* it ends with a flash of 1/15 s */
    ok(e > -0.08 && e < 0.01, "time set to the second");
}
/* Settings in the battery RAM, in 0.01 s */
static int corr(void) { return (short)(rram[21] | rram[22] << 8); }
static void set_corr(int v) { rram[21] = (u8)v; rram[22] = (u8)(v >> 8); fix_sum(); reset_mcu(); run_ms(1000); }

/* Daylight saving: the rules themselves are checked by test/dst_test.py */
static void set_dst(int v) { rram[23] = (u8)v; fix_sum(); reset_mcu(); run_ms(300); }
static void dst_tests(int traditional)
{
    title("daylight saving time");
    factory(); set_rtc(27, 3, 28, 1, 59, 57); set_dst(2);
    double a = rtc_time(); u64 n0 = now; run_ms(4000); ok(is_time(27, 3, 28, 3, 0), "spring: 2:00 becomes 3:00");
    ok(fabs(rtc_time() - a - 3600 - (double)(now - n0) / FOSC) < 1e-6, "by exactly an hour, the seconds undisturbed");
    ok(rram[23] == 0x12, "summer time noted"); expect(" 3:00");
    set_rtc(27, 10, 31, 2, 59, 57); run_ms(4000); ok(is_time(27, 10, 31, 2, 0) && rram[23] == 2, "autumn: 3:00 becomes 2:00");
    set_rtc(27, 10, 31, 2, 59, 57); run_ms(4000); ok(is_time(27, 10, 31, 3, 0), "only once");
    set_dst(0x12); run_ms(300); ok(is_time(27, 10, 31, 2, 0), "due while without power: at start");
    set_rtc(27, 3, 28, 1, 59, 57); set_dst(0); run_ms(4000); ok(is_time(27, 3, 28, 2, 0), "off: nothing happens");

    title("daylight saving and alarms, corrections, menus");
    factory(); set_rtc(27, 3, 28, 1, 59, 57); rram[5] = 3 | 32; rram[6] = 0; set_dst(2);
    ok(heard(5000) > 0, "alarm at 3:00 rings after the change"); tap_set(); run_ms(500);
    factory(); set_rtc(27, 3, 28, 4, 0, 0); set_dst(0x13); rram[21] = 100; rram[22] = 0; fix_sum(); reset_mcu();
    set_rtc(27, 10, 31, 3, 59, 57); run_ms(4000); ok(is_time(27, 10, 31, 3, 0), "Eastern Europe: 4:00 becomes 3:00");
    set_rtc(27, 10, 31, 5, 0, 28); run_ms(300); a = rtc_time(); n0 = now; run_ms(5000);
    ok(fabs(rtc_time() - a - 1 - (double)(now - n0) / FOSC) < 0.0125, "correction in the same night");
    factory(); set_rtc(27, 3, 28, 1, 59, 50); set_dst(2); to_step(traditional ? 2 : 5); run_ms(12000);
    ok(is_time(27, 3, 28, 2, 0), "waits while the menu is open"); run_ms(60000); ok(is_time(27, 3, 28, 3, 1), "then changes");

    title("daylight saving: choosing the schedule");
    static const char *name[] = { "d5:Gb", "d5:EU", "d5:EE", "d5:U5", "d5:AU", "d5:N2", "d5:CL", "d5:1L", "d5:EG", "d5:Lb", "d5:--" };
    factory(); set_rtc(26, 7, 15, 12, 34, 0); run_ms(300);
    if (traditional) { press(1, 1, 80); for (int i = tm(); i < 13 + has_t0(); i++) tap_set(); } else to_step(21 + has_t0());
    expect("d5:--"); for (int i = 0; i < 11; i++) { tap_up(1); expect(name[i]); }
    tap_up(2); expect("d5:EU"); run_ms(15500); ok(rram[23] == 0x12 && is_time(26, 7, 15, 12, 34), "in July: summer time, the clock stays as it is");
    if (traditional) press(1, 0, 1600); else to_step(3);
    for (int i = 0; i < (traditional ? 3 : 0); i++) tap_set();
    if (!traditional) { press(1, 0, 80); run_ms(15500); to_step(1); }
    tap_up(5); ok(is_time(26, 12, 15, 12, 34) && rram[23] == 2, "date set to December: winter time"); run_ms(15500);
    ldr_on = 1; light_begin(2); flash_light(light_t0, 4, 200, 2, 0); ok(rram[23] == 0x16, "New Zealand from the page, in December: summer time");
    flash_light(light_longest, 4, 200, 2, 0); ok(rram[23] == 0x0A, "Lebanon, with the time"); ok(ram_is(2, "0916"), "hourly report from the same bytes");
    flash_light(light_all, 4, 200, 2, 0); ok(rram[23] == 0, "off from the page"); ldr_on = 0;
}

static void drift_tests(int traditional)
{
    title("setting the time keeps the correction");
    factory(); light_begin(2); flash_light(light_all, 4, 200, 2, 0); ok(corr() == -342, "-3.42 s from the page");
    set_by_light(light_noon, 100); set_by_light(light_later, 10); set_by_light(light_noon, -3599.5); ok(corr() == -342, "time from the page");
    run_ms(2000); press(1, 0, traditional ? 1600 : 3100); tap_up(1); tap_set(); tap_up(1); run_ms(15500); ok(corr() == -342, "time from the buttons");
    if (is8g && !voice) {
        /* TCOMP builds: a time set less than a day ago gets the correction for the whole hours since then */
        correction(0, "none in the night just after the time was set");
        correction(-3.42, "then whole days");
        set_by_light(light_noon, 100);
        /* correction() adds one more minute that the clock sees change (06:00 to 05:00 keeps minute 0) */
        for (int n = 1; n <= 12 * 60 - 1; n++) {
            set_rtc(26, 12, 14, (12 * 60 + n) / 60, (12 * 60 + n) % 60, 0); run_ms(110);
        }
        correction(-1.71, "12 hours after the time was set: half");
        correction(-3.42, "and whole days after that");
        set_by_light(light_noon, 100);
        for (int n = 1; n <= 24 * 60 - 1; n++) {
            set_rtc(26, 12, 13 + (12 * 60 + n) / 1440, (12 * 60 + n) / 60 % 24, (12 * 60 + n) % 60, 0); run_ms(110);
        }
        tap_set(); run_ms(5000);                     /* the loop passed 8:00: stop the alarm, it would block the page */
        correction(-3.42, "24 hours or more: whole");
        set_by_light(light_noon, 100); reset_mcu(); run_ms(1000);
        correction(-3.42, "whole after a restart: not known since when");
    } else {
        correction(-3.42, "applied");
    }
    ldr_on = 0;

    title("corrections in steps of 0.01 s");
    static const int fine[] = { 1, -1, 4, 50, 99, -99, 101, -342, 899, -899, 900 };
    factory();
    for (unsigned i = 0; i < sizeof fine / sizeof *fine; i++) {
        char what[32]; snprintf(what, sizeof what, "%.2f s", fine[i] / 100.);
        set_corr(fine[i]); correction(fine[i] / 100., what);
    }

    set_corr(120); reset_mcu(); run_ms(1000); correction(1.2, "correction after a restart");

    title("temperature compensation");
    if (is8g) {
        /* a night after a day at two temperatures: 0.00294 s x average of (T - T0)^2 */
        static const struct { double t0, base, a, b; } day[] = { { 25, 0, 15, 15 }, { 25, -2.1, 18, 28 }, { 26.5, 1, 26.5, 26.5 }, { 35, 9, -5, -5 }, { 25, 0, 60, 60 } };
        for (unsigned i = 0; i < sizeof day / sizeof *day; i++) {
            factory(); rram[29] = (u8)lround(day[i].t0 * 10 - 149);
            set_temp(day[i].a); set_corr((int)lround(day[i].base * 100));
            for (int n = 0; n < 60; n++) {
                if (n == 30) { set_temp(day[i].b); run_ms(6000); }
                set_rtc(26, 12, 14, 8, n, 59); run_ms(1300);
            }
            double comp = .0029376 * (pow(day[i].a - day[i].t0, 2) + pow(day[i].b - day[i].t0, 2)) / 2;
            char what[60]; snprintf(what, sizeof what, "T0 %.1f, at %.1f and %.1f: %+.2f %+.2f s", day[i].t0, day[i].a, day[i].b, day[i].base, comp);
            set_rtc(26, 12, 15, 5, 0, 28); run_ms(300); double t0 = rtc_time(); u64 n0 = now; run_ms(14500);
            double got = rtc_time() - t0 - (double)(now - n0) / FOSC, want = day[i].base + comp;
            ok(fabs(got - want) < 0.02 + 0.03 * comp, what); if (fabs(got - want) >= 0.02 + 0.03 * comp) printf("  moved %.3f, not %.3f s\n", got, want);
            ok(corr() == (int)lround(day[i].base * 100), "the setting stays");
        }
        /* the same day with the displayed temperature corrected, and in F: exactly the same result */
        double first = 0;
        for (int i = 0; i < 4; i++) {
            static const signed char offset[] = { 0, 9, -9, -9 };
            factory(); set_temp(15); rram[29] = 101; rram[15] = (u8)offset[i]; if (i == 3) rram[1] |= 8; set_corr(0);
            run_ms(16000);
            for (int n = 0; n < 5; n++) { set_rtc(26, 12, 14, 10, n, 59); run_ms(1300); }   /* no alarm: it would eat the next reset */
            set_rtc(26, 12, 15, 5, 0, 28); run_ms(300); double t0 = rtc_time(); u64 n0 = now; run_ms(5000);
            double got = rtc_time() - t0 - (double)(now - n0) / FOSC;
            if (!i) first = got;
            char what[60]; snprintf(what, sizeof what, "temperature correction %+d%s: %.3f s", offset[i], i == 3 ? ", F" : "", got);
            ok(got > 0.25 && fabs(got - first) < 0.0125 && (signed char)rram[15] == offset[i], what);
        }
        set_temp(25);
        factory(); light_begin(2); flash_light(light_t0, 4, 200, 2, 0);
        ok(rram[29] == 116 && corr() == -342, "T0 from the page: 26.5 C, with the correction");
        run_ms(2000); if (traditional) { press(1, 1, 80); for (int i = tm(); i < 13; i++) tap_set(); } else to_step(21);
        expect("26:5t"); tap_up(1); expect("27:0t"); tap_up(16); expect("35:0t"); tap_up(1); expect("-- t"); tap_up(1); expect("15:0t"); tap_up(1); expect("15:5t");
        run_ms(15500); ok(rram[29] == 6 && corr() == -342, "set with the buttons");
        ldr_on = 0;
    } else {
        factory(); light_begin(2); flash_light(light_t0, 4, 200, 2, 0); ok(rram[29] == 0 && corr() == -342, "not in this version: ignored"); ldr_on = 0;
    }

    dst_tests(traditional);

    title("time correction in the menu");
    if (traditional) {
        factory(); light_begin(2); flash_light(light_all, 4, 200, 2, 0); run_ms(2000);
        press(1, 1, 80); for (int i = tm(); i < 11; i++) tap_set();
        expect("-3:4d"); tap_up(1); expect("-3:0d"); tap_up(1); expect("-2:5d"); tap_set(); expect("-2:50"); tap_up(8); expect("-2:42"); press(1, 0, 1600); ok(corr() == -242, "hundredths saved");
        ldr_on = 0;
    }

    if (!is8g) return;
    title("settings of the previous firmware");
    static u8 old[30] = { 0xC2, 0x35, 7, 21, 2, 6 | 32, 30, 8, 0, 8, 0, 8, 0, 8, 0, 0xFE, 3, 1, 2, 4, 3, 5, 6, 7, 1, 8, 0xFD, 2, 0, 0 };
#define COLOURS "51627413"
#define START() memcpy(rram, old, 30); fix_sum(); reset_mcu(); run_ms(400)
    START();
    ok(ram_is(0, "C735" "0715" "1A" "261E0800080008000800" "FE" COLOURS "28" "D4FE" "00000000000000"), "whole seconds version converted");
    static const u8 rest[] = { 1, 2, 4, 3, 5, 6, 7, 1, 0x28, 0xF9, 12, 0, 5, 0 };      /* 16-29 of the later ones: correction -7 */
    memcpy(old, rram, 16); memcpy(old + 16, rest, 14);
    old[0] = 0xC3; START(); ok(ram_is(0, "C735" "0715" "1A") && ram_is(15, "FE" COLOURS "28" "A2FE" "00000000000000"), "half-second version converted");
    old[0] = 0xC4; START(); ok(ram_is(0, "C735" "0715" "1A") && ram_is(15, "FE" COLOURS "28" "BAFF" "00000000000000"), "hours version converted");
    old[0] = 0xC5; START(); ok(ram_is(0, "C735" "0715" "1A") && ram_is(15, "FE" COLOURS "28" "BAFF" "00000000000000"), "0.1 s version converted");
    reset_mcu(); run_ms(400); ok(corr() == -70, "converted only once");
    /* the version before this one: same layout, with automatic correction on and a measurement under way */
    rram[0] = 0xC6; rram[1] |= 0x40; rram[23] = 0x78; rram[26] = 0x80; rram[27] = 0x34; rram[28] = 0x92; set_corr(-213);
    ok(ram_is(0, "C735") && ram_is(23, "000000000000") && corr() == -213, "kept from the version with automatic correction, old data cleared"); correction(-2.13, "and applied");
}

static void light_tests(int traditional)
{
    static const struct { const char *name; int frames, late; double white, black, rise, fall; } way[] = {
        { "normal speed", 4, 0, 200, 2, .03, .03 },
        { "fast", 3, 0, 200, 2, .03, .03 },
        { "slow", 6, 3, 200, 2, .03, .03 },
        { "slow sensor, late frames", 4, 3, 200, 2, .04, .10 },
        { "very slow sensor", 4, 0, 200, 2, .06, .20 },
        { "bright screen", 4, 3, 600, 2, .04, .15 },
        { "dim screen", 4, 3, 40, 2, .04, .10 },
        { "room light on the sensor", 4, 0, 40, 20, .04, .10 },
    };
    title("light: time");
    factory();
    u8 before[31]; memcpy(before, rram, 31);
    for (unsigned i = 0; i < sizeof way / sizeof *way; i++) {
        set_rtc(19, 1, 1, 12, 34, 0);
        ldr_rise = way[i].rise; ldr_fall = way[i].fall;
        light_begin(way[i].black);
        flash_light(light_time, way[i].frames, way[i].white, way[i].black, way[i].late);
        rtc_run();
        ok(is_time(26, 12, 16, 14, 35) && bcd(rt[0] & 0x7F) == 20, way[i].name);
    }
    ok(!memcmp(before, rram, 31), "settings untouched");
    ldr_rise = .04; ldr_fall = .10;

    title("light: everything");
    set_rtc(19, 1, 1, 12, 34, 0); light_begin(2);
    flash_light(light_all, 4, 200, 2, 3);
    expect("doNE");
    ok(is_time(26, 12, 16, 14, 35), "time");
    /* h24 0, daily 0, F, brightness 2; report 9-22; 3 alarms */
    ok(ram_is(1, "2809161B" "261E173B2905"), "flags, hourly report, alarms");
    ok(ram_is(15, "FD") && ram_is(20, "15AAFE"), "temperature, melody, correction, pages");
    run_ms(1500); if (traditional) expect("p 2:35");
    reset_mcu(); run_ms(400); ok(ram_is(1, "2809161B"), "kept after a power cut");
    light_begin(2); flash_light(light_colors, 4, 200, 2, 0);
    ok(ram_is(4, "13") && ram_is(16, "37261574"), "colours");
    set_rtc(19, 1, 1, 12, 34, 0); run_ms(2000);
    flash_light(light_longest, 4, 200, 2, 0); ok(is_time(26, 12, 16, 14, 35) && ram_is(4, "15373B"), "longest message");

    title("light: errors and interruptions");
    factory(); memcpy(before, rram, 31);
    light_begin(2);
    flash_light(light_bad_date, 4, 200, 2, 0); expect(" Err");
    ok(is_time(19, 1, 1, 12, 34), "30 February is refused"); run_ms(2000);
    static unsigned char cut[200];
    int n = (int)strlen((const char *)light_all);
    for (int i = 9; i < n; i += 5) {
        memcpy(cut, light_all, sizeof light_all); cut[i] = cut[i] == 2 ? 3 : 2;
        flash_light(cut, 3, 200, 2, 0); run_ms(1500);
        if (i == 49) { memcpy(cut, light_all, sizeof light_all); cut[i] = 0; flash_light(cut, 3, 200, 2, 0); expect(" rEC"); run_ms(1500); }
    }
    ok(!memcmp(before, rram, 31), "no damaged message is accepted");
    ok(bcd(rt[6]) == 19, "nor its time"); run_ms(2000);
    flash_light(light_time, 4, 200, 2, 0); ok(bcd(rt[6]) == 26, "works again afterwards");
    srand(7);
    for (int i = 0; i < 600; i++) { ldr_light(rand() % 300 + 1); run_ms((unsigned)rand() % 250 + 5); }
    ok(!memcmp(before, rram, 31) && bcd(rt[6]) == 26, "random light does nothing");
    ldr_light(35); run_ms(8000); screen(); ok(level == 3, "brightness still follows the room");
    ldr_light(.2); run_ms(8000); screen(); ok(level == 1, "and dims in the dark");
    if (traditional) {
        press(1, 0, 1600); flash_light(light_all, 4, 200, 2, 0); ok(!memcmp(before, rram, 31), "ignored while setting the clock");
        press(1, 0, 1600);
    }
    ldr_on = 0;
    drift_tests(traditional);
}

/* Prompts exist in the VOICE=1 build only. */
static void voice_tests(void)
{
    title("spoken prompts");
    factory(); run_ms(1500);
    ok(spoken(1000) == 0, "silent on the home screen");
    tap_set(); ok(spoken(500) == 0, "looking things up is silent"); run_ms(4300);
    press(1, 0, 1600); int n = spoken(5000);
    ok(n > 900 && n < 1800, "set clock, hour"); expect("12:34");
    tap_set(); n = spoken(3000); ok(n > 250 && n < 700, "minute");
    tap_set(); tap_up(1); ok(spoken(20) > 0, "still speaking after a key"); expect("2020"); tap_up(2); expect("2022");
    press(1, 0, 1600); ok(spoken(3000) > 300, "saved");
    tap_up(1); tap_up(1); ok(spoken(3000) > 600, "alarm off");
    tap_up(1); ok(spoken(3000) > 600, "alarm on"); run_ms(4300);

    title("alarm during a prompt, snooze prompt");
    set_rtc(22, 1, 2, 7, 59, 58); run_ms(700);
    tap_up(1); tap_up(1); tap_up(1); run_ms(150);
    ok(spoken(60) > 0, "speaking just before 8:00");
    run_ms(1000);                          /* the last pulse and first note can look like an odd tone */
    ok(near(heard(2500), 1319) && tone_hz() < 10000, "alarm replaces the prompt");
    key_up = 1; run_ms(60); key_up = 0; ok(spoken(3000) > 250, "snooze");
    press(1, 0, 80); run_ms(4300);

    title("voice switched off");
    set_rtc(22, 1, 2, 12, 0, 30);
    press(1, 1, 80); for (int i = tm(); i < 11; i++) tap_set();
    expect("oN~ U"); tap_up(1); expect("--~ U"); ok(spoken(1500) == 0, "off at once");
    press(1, 0, 1600); ok(spoken(1500) == 0, "leaving is silent");
    reset_mcu(); run_ms(500);
    press(1, 0, 1600); ok(spoken(1500) == 0, "remembered after a power cut"); press(1, 0, 1600);
    press(1, 1, 80); for (int i = tm(); i < 11; i++) tap_set();
    tap_up(1); expect("oN~ U"); run_ms(50); press(1, 0, 1600); ok(spoken(2000) > 300, "on again");
    press(1, 1, 3200); ok(spoken(1000) == 0, "silent after a reset");
}

static void traditional_tests(void)
{
    static const char *options[] = { "24H ", " 7~21", " 7~21", "AL~ 1", "oN: E", "oN~ L", " L~3 ",
        " 25*C", "   *C", "dC~ 3", "dU~ 1", "oN~ U", " 0:0d", " 0:00", "dP~ 1" };
    char b[32];

    title("first start, alarm, snooze");
    memset(rram, 0x77, sizeof rram);
    rt[0] = 0x80; rt[7] = 0x80;
    set_temp(25); adc_light = 100;
    reset_mcu(); run_ms(400);
    expect(" 7:59");
    ok(quiet_defaults(), "alarms and hourly beep off by default");
    ok(heard(12000) == 0, "so 8:00 is silent");
    set_rtc(19, 1, 1, 8, 59, 58); ok(heard(4000) == 0, "and 9:00 too");
    fixture(); set_rtc(19, 1, 1, 7, 59, 50); run_ms(400);
    ok(near(heard(11000), 1319), "alarm at 8:00");
    tap_up(1);
    ok(heard(1000) == 0, "UP silences it");
    for (int i = 0; i < 20; i++) ok(strchr(screen(), ':') != NULL, "steady colon while snoozing");
    for (int m = 0; m < 8; m++) { set_rtc(19, 1, 1, 8, m, 58); ok(heard(2500) == 0, "silent during the snooze"); }
    set_rtc(19, 1, 1, 8, 8, 58);
    ok(near(heard(4000), 1319), "rings again after 9 minutes");
    press(1, 0, 80);
    ok(heard(1000) == 0, "SET turns it off");
    for (int m = 9; m < 20; m++) { set_rtc(19, 1, 1, 8, m, 58); run_ms(2200); }
    ok(heard(500) == 0, "and it stays off");
    set_rtc(19, 1, 1, 7, 59, 58); run_ms(3000);
    tap_up(1); tap_set(); expect("oFF "); expect_in(" 8:00", 5000);
    for (int m = 0; m < 12; m++) { set_rtc(19, 1, 1, 8, m, 58); ok(heard(2200) == 0, "SET cancels a snooze"); }

    title("switching off the snoozing alarm cancels its snooze");
    /* two alarms in use, at h1 and h2, both on */
#define TWO_ALARMS(h1, h2) rram[4] = (u8)((rram[4] & ~7) | 2); rram[5] = (h1) | 0x20; rram[6] = 0; \
        rram[7] = (h2) | 0x20; rram[8] = 0; fix_sum(); reset_mcu(); run_ms(300)
#define SNOOZED_AT_8() set_rtc(19, 1, 1, 7, 59, 58); ok(heard(4000) > 0, "the 8:00 alarm rings"); \
        tap_up(1); ok(heard(1000) == 0, "UP snoozes it")
#define AFTER_SNOOZE(rings, what) for (int m = 1; m < 8; m++) { set_rtc(19, 1, 1, 8, m, 58); run_ms(2500); } \
        set_rtc(19, 1, 1, 8, 8, 58); ok((heard(4000) > 0) == (rings), what); tap_set(); run_ms(500)
    TWO_ALARMS(8, 7); SNOOZED_AT_8();
    tap_up(1); tap_up(1); expect("oFF "); ok(!(rram[5] & 0x20), "UP, UP: alarm 1 off");
    AFTER_SNOOZE(0, "alarm 1 off while snoozing: it does not ring again");
    TWO_ALARMS(7, 8); SNOOZED_AT_8();
    tap_up(1); tap_up(1); expect("oFF "); ok(!(rram[5] & 0x20) && (rram[7] & 0x20), "alarm 1 off, alarm 2 still on");
    AFTER_SNOOZE(1, "another alarm off: the snooze of alarm 2 stays");
    TWO_ALARMS(7, 8); SNOOZED_AT_8();
    press(1, 1, 80); expect("24H "); tap_set(); tap_set(); tap_set(); expect("AL~ 2"); tap_up(4); expect("AL~ 1");
    press(1, 0, 1600); ok((rram[4] & 7) == 1, "number of alarms down to 1");
    AFTER_SNOOZE(0, "alarm 2 no longer in use: its snooze ends too");
    TWO_ALARMS(7, 8); SNOOZED_AT_8();
    AFTER_SNOOZE(1, "and without a change it rings again");
#undef TWO_ALARMS
#undef SNOOZED_AT_8
#undef AFTER_SNOOZE

    title("home screen shows only the time");
    factory();
    for (int i = 0; i < 40; i++) { ok(!strncmp(screen(), "12", 2), "time"); run_ms(400); }

    title("tap SET: date, weekday, temperature");
    tap_set(); expect(" 1~01"); tap_set(); expect(" -2-"); tap_set(); expect(" 25*C"); tap_set(); expect("12:34");
    tap_set(); expect(" 1~01"); run_ms(4300); expect("12:34");

    title("tap UP: alarm, and switch it");
    tap_up(1); expect(" 8:00"); tap_up(1); expect("oFF "); run_ms(4300); expect("12:34");
    reset_mcu(); run_ms(500);
    tap_up(1); expect("oFF "); tap_up(1); expect(" 8:00"); tap_set(); expect("12:34");

    title("hold SET: set the clock");
    press(1, 0, 1600);
    expect("12:34"); expect("  :34"); tap_up(2); expect("14:34");
    tap_set(); expect("14:  "); tap_up(1); expect("14:35");
    tap_set(); expect("2019"); tap_up(7); tap_set(); tap_up(11); tap_set(); tap_up(15); expect("12~16");
    tap_set(); expect("14:35");
    ok(is_time(26, 12, 16, 14, 35), "clock set");
    tap_set(); expect("12~16"); tap_set(); expect(" -3-"); run_ms(4300);
    press(1, 0, 1600); tap_up(1); press(1, 0, 1600);
    ok(is_time(26, 12, 16, 15, 35), "holding SET finishes early");
    expect("15:35"); expect("1535"); run_ms(600); expect("15:35");
    press(1, 0, 1600); run_ms(15300); tap_set(); expect("12~16"); run_ms(4300);

    title("hold UP: set the alarm, which switches it on");
    tap_up(1); tap_up(1); expect("oFF "); run_ms(4300);
    press(0, 1, 1600); expect("  :00"); tap_up(22); expect(" 6:00");
    tap_set(); expect(" 6:  "); tap_up(30); expect(" 6:30");
    tap_set(); expect(" 6:30"); run_ms(4300); expect("15:35");
    set_rtc(26, 12, 17, 6, 29, 58); ok(near(heard(4000), 1319), "alarm at the new time");
    tap_set();

    title("holding UP repeats");
    set_rtc(26, 12, 17, 10, 0, 0); run_ms(200);
    press(1, 0, 1600); tap_set(); press(0, 1, 2200); press(1, 0, 1600); rtc_run();
    ok(bcd(rt[1]) >= 9 && bcd(rt[1]) <= 13, "minutes advance while held");

    title("tap both: options");
    factory();
    press(1, 1, 80);
    for (int i = 0; i < 15; i++) { if ((tm() && i == 9) || (!voice && i == 11)) continue; if (i == 14 && has_t0()) { expect("-- t"); tap_set(); } if (i == 14 && has_dst()) { expect("d5:--"); tap_set(); } expect(options[i]); tap_set(); }
    expect("12:34");
    tap_set(); expect(" 1~01"); run_ms(4300);              /* keys work right after leaving */

    title("several alarms");
    press(1, 1, 80); tap_set(); tap_set(); tap_set(); tap_up(2); expect("AL~ 3");
    press(1, 0, 1600); expect("12:34");
    tap_up(1); expect("A1  "); expect(" 8:00");
    tap_set(); expect("A2  "); expect("oFF ");
    tap_up(1); expect(" 8:00");
    press(0, 1, 1600); expect(" 8:00"); tap_up(1); tap_set(); tap_set(); expect("A2  "); expect(" 9:00");
    tap_set(); expect("A3  "); expect("oFF "); tap_set(); expect("12:34");
    set_rtc(19, 1, 2, 8, 59, 58); ok(near(heard(3000), 1319), "alarm 2 rings");
    tap_set();

    title("melody preview in the options");
    set_rtc(19, 1, 2, 12, 0, 30);
    press(1, 1, 80); for (int i = tm(); i < 10; i++) tap_set();
    expect("dU~ 1"); tap_up(1); snprintf(b, sizeof b, "dU~ 2"); expect(b);
    ok(heard(500) > 0, "preview"); press(1, 0, 1600); ok(heard(500) == 0, "stops on leaving");

    if (voice) voice_tests(); else light_tests(1);

    title("reset with SET+UP");
    press(1, 1, 3200);
    ok(is_time(19, 1, 1, 7, 59), "07:59 on 2019-01-01");
    ok(quiet_defaults() && heard(11000) == 0, "alarms off: 8:00 is silent");
}

static void has(const char *want) { if (!strstr(tx, want)) printf("  report:%s\n", tx); ok(strstr(tx, want) != NULL, want); }
static void next_report(void) { tx_n = 0; tx[0] = 0; run_ms(10000); }

static void report_tests(void)
{
    title("battery charger");
    rt[8] = 0xA5; rt[7] = 0x80;          /* left on and write-protected by other firmware */
    reset_mcu(); run_ms(1000); ok(rt[8] == 0, "turned off at start");

    title("status report on the serial port");
    factory();
    if (!is8g || voice || !tm()) { next_report(); ok(!tx_n, "no report in this build or with this display"); return; }
    rram[12] = 8; rram[15] = (u8)-2; rram[21] = (u8)-342; rram[22] = 0xFE;
    set_rtc(26, 12, 16, 18, 25, 30); run_ms(100);
    fix_sum(); adc_light = 265; adc_temp = 512; reset_mcu(); max_gap = 0; tx_n = 0; run_ms(4000);
    has("time 2026-12-16 Wed 18:25:3"); has("up 0:00:01\r\n");
    has("\ncorr -3.42 s/d, done +0.00 s\r\n");
    has("adc temp 512 avg 512 = +23 C, light 265 avg 265 lvl 3, vcc 5009 mV\r\n");
    has("rx light 265-265, unit 0 ms, ok 0, err 0\r\n");
    has("alarm daily, 08:00 on, tune 1\r\n"); has("bn auto, chime 7-21, temp ofs -2 C, col 3, dst 0\r\n");
    unsigned n = tx_n; run_ms(5000); ok(tx_n == n, "quiet between reports");
    /* 60 s of reports while using the buttons: the fault checks watch the shared pin */
    for (int i = 0; i < 12; i++) { run_ms(4900); press(0, 1, 80); }
    next_report(); ok(strstr(tx, "opt ") != NULL, "still reporting");
    correction(-3.42, "-3.42 s at night"); next_report(); run_ms(2000); has("done -3.42 s\r\n");
    correction(-3.42, "and the next"); next_report(); run_ms(2000); has("done -6.84 s\r\n");
    set_rtc(26, 12, 16, 18, 30, 0); reset_mcu(); next_report(); has("done +0.00 s\r\n");

    rram[29] = 116; set_corr(-342); set_rtc(26, 12, 16, 18, 30, 58); next_report(); next_report(); has("corr -3.42 s/d, T0 26.5 C +0.01 s/d, done +0.00 s\r\n");

    /* docs/SERIAL.md, Timing: the time in the report is the DS1302's when the first character starts */
    double low = 1e9, high = -1e9;
    for (int i = 0; i < 40; i++) {
        int h, m, sec, frac, n2 = 0;
        for (int k = 0; k < 200 && tx_n; k++) { tx_n = 0; run_ms(50); }          /* wait for silence */
        sec_t -= (u64)(0.0137 * FOSC);                   /* another position within the second */
        if (i == 20) { set_rtc(26, 12, 16, 7, 59, 40); adc_light = 900; }       /* from here on an alarm rings */
        int up = i % 4 == 3;
        if (up) { run_ms(5000); key_at = now; key_up = 1; }
        u64 limit = now + 12 * FOSC;
        if (up) { run_ms(6003); key_at = now; key_up = 0; }
        while (tx_n < 45 && now < limit) run_ms(5);
        const char *t = strstr(tx, "time 20");
        if (!t || sscanf(t + 20, "%d:%d:%d.%n%d", &h, &m, &sec, &n2, &frac) < 4) { ok(0, "time in the report"); printf("%s\n", tx); break; }
        double said = h * 3600 + m * 60 + sec + frac / (t[20 + n2 + 2] == ',' ? 100. : 1000.), late = fmod(tx_mark, 86400) - said;
        if (late < low) low = late;
        if (late > high) high = late;
        run_ms(1500); ok(*tx == '\r', "starts with the mark");
        if (getenv("MARKS")) printf("  %2d: late by %6.2f ms\n", i, late * 1000);
    }
    printf("  time in the report: %.2f to %.2f ms before the mark\n", low * 1000, high * 1000);
    ok(low > -0.0002 && high < 0.0112, "time in the report belongs to the mark");
    printf("  longest main loop step %.1f ms\n", (double)max_gap / MS);
    ok(max_gap < 20 * MS, "the clock is not held up");
}

int main(int argc, char **argv)
{
    if (argc < 3 || (strcmp(argv[1], "stc8g") && strcmp(argv[1], "stc15w"))) {
        fprintf(stderr, "usage: sim <stc8g|stc15w> <hex>\n");
        return 2;
    }
    is8g = !strcmp(argv[1], "stc8g");
    if (getenv("SIM_RTC"))
        rtc_noreset = !strcmp(getenv("SIM_RTC"), "noreset") ? 1 : !strcmp(getenv("SIM_RTC"), "gated") ? 2 : 0;
    xram_size = is8g ? 1024 : 256;
    if (is8g) {
        SDI = (pin_t){0x90,0}; EN = (pin_t){0x90,1}; CLK = (pin_t){0xB0,7}; LE = (pin_t){0xB0,6};
        RTC_IO = (pin_t){0xB0,4}; RTC_CE = (pin_t){0xB0,5};
    } else {
        SDI = (pin_t){0x90,2}; EN = (pin_t){0x90,3}; CLK = (pin_t){0x90,1}; LE = (pin_t){0x90,0};
        RTC_IO = (pin_t){0xB0,6}; RTC_CE = (pin_t){0xB0,7};
    }
    D0 = (pin_t){0xC8,4}; D1 = (pin_t){0xC8,5}; RTC_CK = (pin_t){0xB0,3}; BUZ = (pin_t){0xB0,2};
    if (getenv("BUZZER_LOG")) buz_log = fopen(getenv("BUZZER_LOG"), "wb");
    load_hex(argv[2]);
    printf("%s: %u bytes of code\n", argv[1], code_end);
    if (argc > 4 && strcmp(argv[4], "rgb")) i2c_dev = argv[4];
    if (argc > 3 && atoi(argv[3])) {
        tx_print = 1;
        rt[0] = 0x80;
        adc_temp = 512; adc_light = 300;
        reset_mcu();
        run_ms((unsigned)atoi(argv[3]) * 1000);
        const char *s = screen();
        printf("\nscreen: \"%s\" colours %d %d %d %d\n", s, seen_rgb[0], seen_rgb[1], seen_rgb[2], seen_rgb[3]);
        if (*i2c_dev) { printf("%s control %02X, memory", i2c_dev, i_ctl); for (int i = 0; i < 16; i++) printf(" %02X", i_disp[i]); puts(""); }
        return failures != 0;
    }
    voice = argc > 6 && !strcmp(argv[6], "voice");
    if (argc > 5 && !strcmp(argv[5], "traditional")) traditional_tests();
    else { classic_tests(); light_tests(0); }
    report_tests();
    printf("%s %s %s: %d checks, %d failures, %.0f s simulated, deepest stack 0x%02X\n",
           argv[1], argc > 5 ? argv[5] : "classic", argc > 4 ? argv[4] : "rgb", checks, failures, (double)now / FOSC, max_sp);
    return failures != 0;
}
