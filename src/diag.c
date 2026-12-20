/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Bring-up diagnostic (make diag-flash, then make monitor). Not part of the clock firmware.
   Reports on P3.1/TxD at 9600 baud. Scans for a two-wire display on D0/D1 and tries the
   common LED drivers, then drives the shift-register display slowly. No interrupts. */
#include "board.h"
#include "ds1302.h"

__sbit __at(0x8D) TF0;

#ifdef MCU_STC8G
#define MCU_NAME "STC8G build"
#else
#define MCU_NAME "STC15W build"
#endif

static void delay_ms(uint16_t ms)
{
    TMOD = 0;
    while (ms--) {
        TR0 = 0;
        TL0 = (65536UL - FOSC / 1000) & 0xFF;
        TH0 = (65536UL - FOSC / 1000) >> 8;
        TF0 = 0;
        TR0 = 1;
        while (!TF0)
            ;
        WDT_CONTR = 0x37;
    }
}

static void delay_10us(void)
{
    uint8_t i = 60;
    while (--i)
        ;
}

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

static void hex(uint8_t v)
{
    static const __code char d[] = "0123456789ABCDEF";
    ch(d[v >> 4]);
    ch(d[v & 15]);
}

static void number(uint16_t v)
{
    uint16_t div = 10000;

    while (div > 1 && v < div)
        div /= 10;
    for (; div; div /= 10)
        ch('0' + v / div % 10);
}

/* Drives a pin both ways and reads the pin itself back: expect "01". */
#define PIN(name, pin) \
    text(name); pin = 0; delay_10us(); ch(pin ? '1' : '0'); \
    pin = 1; delay_10us(); ch(pin ? '1' : '0'); pin = 0

static void shift(uint8_t v)
{
    uint8_t i;
    for (i = 8; i; i--) {
        DISP_SDI = v >> 7;
        v <<= 1;
        delay_10us();
        DISP_CLK = 1;
        delay_10us();
        DISP_CLK = 0;
    }
}

static void show(uint8_t digit, uint8_t color)
{
    DISP_EN = 0;
    shift(0);
    shift(color == 2 ? 0xFF : 0);
    shift(color == 1 ? 0xFF : 0);
    shift(color == 0 ? 0xFF : 0);
    DISP_LE = 1;
    delay_10us();
    DISP_LE = 0;
    DISP_D0 = digit & 1;
    DISP_D1 = digit >> 1;
    delay_10us();
    DISP_EN = 1;
}

/* ---- Two-wire displays (I2C, TM1650, TM1637) on the D0/D1 pins ---- */
static __bit swapped;                    /* 0: SCL = D0, SDA = D1; 1: the reverse */
static __bit lsb_first;                  /* TM1637 bit order */

static void scl(uint8_t v)
{
    if (swapped)
        DISP_D1 = v;
    else
        DISP_D0 = v;
    delay_10us();
}

static void sda(uint8_t v)
{
    if (swapped)
        DISP_D0 = v;
    else
        DISP_D1 = v;
    delay_10us();
}

static uint8_t sda_in(void)
{
    if (swapped)
        return DISP_D0;
    return DISP_D1;
}

static void bus_start(void)
{
    sda(1);
    scl(1);
    sda(0);
    scl(0);
}

static void bus_stop(void)
{
    sda(0);
    scl(1);
    sda(1);
}

/* Returns 1 if the display acknowledged the byte. */
static uint8_t bus_send(uint8_t v)
{
    uint8_t i, ack;

    for (i = 8; i; i--) {
        if (lsb_first) {
            sda(v & 1);
            v >>= 1;
        } else {
            sda(v >> 7);
            v <<= 1;
        }
        scl(1);
        scl(0);
    }
    sda(1);                              /* release for the acknowledge */
    scl(1);
    ack = !sda_in();
    scl(0);
    return ack;
}

static void ack_char(uint8_t ack)
{
    ch(ack ? 'A' : '-');
}

/* Control byte or address, then one data byte */
static void send2(uint8_t a, uint8_t b)
{
    bus_start();
    ack_char(bus_send(a));
    ack_char(bus_send(b));
    bus_stop();
}

static void send1(uint8_t a)
{
    bus_start();
    ack_char(bus_send(a));
    bus_stop();
}

static uint8_t scan(void)
{
    uint8_t a, n = 0;

    for (a = 0; a < 128; a++) {
        bus_start();
        if (bus_send(a << 1)) {
            if (++n <= 8) {
                text(" 0x");
                hex(a);
            }
        }
        bus_stop();
        WDT_CONTR = 0x37;
    }
    text(" (");
    number(n);
    text(" answered)\r\n");
    return n;
}

static void tm1650(const __code uint8_t *p)
{
    uint8_t i;

    send2(0x48, 0x41);                   /* on, brightness 4 of 8 */
    for (i = 0; i < 4; i++)
        send2(0x68 + 2 * i, p[i]);
}

static void tm1637(const __code uint8_t *p)
{
    uint8_t i;

    lsb_first = 1;
    send1(0x40);
    bus_start();
    ack_char(bus_send(0xC0));
    for (i = 0; i < 4; i++)
        ack_char(bus_send(p[i]));
    bus_stop();
    send1(0x8B);                         /* on, brightness 4 of 8 */
    lsb_first = 0;
}

/* All 8 rows, with the pattern in rows 0-3 and again in 4-7 */
static void ht16k33(uint8_t addr, const __code uint8_t *p)
{
    uint8_t i;

    send2(addr << 1, 0x21);                 /* oscillator on */
    send2(addr << 1, 0x81);                 /* display on */
    send2(addr << 1, 0xE7);                 /* brightness 8 of 16 */
    bus_start();
    ack_char(bus_send(addr << 1));
    ack_char(bus_send(0));
    for (i = 0; i < 8; i++) {
        bus_send(p[i & 3]);
        bus_send(0);
    }
    bus_stop();
}

static void two_wire(void)
{
    static const __code uint8_t pat[6][4] = {
        { 0x06, 0x5B, 0x4F, 0x66 },      /* 1234 */
        { 0xFF, 0xFF, 0xFF, 0xFF },
        { 0x80, 0, 0, 0 }, { 0, 0x80, 0, 0 }, { 0, 0, 0x80, 0 }, { 0, 0, 0, 0x80 }
    };
    static const __code char * const __code what[6] = {
        "1234", "all on", "dot 1", "dot 2", "dot 3", "dot 4"
    };
    uint8_t s, i, n;

    P5M0 = 0;                            /* open-drain style pins with weak pull-ups */
#ifdef MCU_STC8G
    P_SW2 |= 0x80;
    P5PU = 0x30;                         /* plus the internal 4K pull-ups */
#endif
    for (s = 0; s < 2; s++) {
        swapped = s;
        sda(1);
        scl(1);
        text(s ? "\r\nscan SCL=D1 SDA=D0:" : "\r\nscan SCL=D0 SDA=D1:");
        n = scan();
        if (!n)
            continue;
        for (i = 0; i < 6; i++) {
            text("TM1650 ");
            text(what[i]);
            ch(' ');
            tm1650(pat[i]);
            text("\r\n");
            delay_ms(i ? 1500 : 3000);
        }
        for (i = 0; i < 6; i++) {
            text("TM1637 ");
            text(what[i]);
            ch(' ');
            tm1637(pat[i]);
            text("\r\n");
            delay_ms(i ? 1500 : 3000);
        }
        for (i = 0x70; i < 0x78; i++) {
            bus_start();
            n = bus_send(i << 1);
            bus_stop();
            if (!n)
                continue;
            text("HT16K33 1234 at ");
            hex(i);
            ch(' ');
            ht16k33(i, pat[0]);
            text("\r\n");
            delay_ms(3000);
        }
    }
#ifdef MCU_STC8G
    P5PU = 0;
    P_SW2 &= 0x7F;
#endif
    P5M0 = 0x30;
}

/* 0xFFFF = the converter never finished */
static uint16_t adc(uint8_t c)
{
    uint16_t left = 20000;
#ifdef MCU_STC8G
    ADC_CONTR = 0xC0 | c;
    while (!(ADC_CONTR & 0x20))
        if (!--left)
            return 0xFFFF;
    ADC_CONTR = 0x80 | c;
    return ((uint16_t)(ADC_RES & 3) << 8) | ADC_RESL;
#else
    ADC_CONTR = 0x88 | c;
    while (!(ADC_CONTR & 0x10))
        if (!--left)
            return 0xFFFF;
    ADC_CONTR = 0x80 | c;
    return ((uint16_t)ADC_RES << 2) | (ADC_RESL & 3);
#endif
}

static void report(void)
{
    text("\r\npins (want 01): ");
    PIN("SDI=", DISP_SDI);
    PIN(" CLK=", DISP_CLK);
    PIN(" LE=", DISP_LE);
    PIN(" EN=", DISP_EN);
    PIN(" D0=", DISP_D0);
    PIN(" D1=", DISP_D1);
    text("\r\ntemp adc=");
    number(adc(ADC_CH_TEMP));
    text(" light adc=");
    number(adc(ADC_CH_LIGHT));
#ifdef MCU_STC8G
    {
        uint16_t ref = adc(15);          /* internal 1.19 V reference against VCC */

        text(" supply mV=");
        number(ref ? (uint16_t)(1190UL * 1023 / ref) : 0);
    }
#endif
    text("\r\nrtc ");
    text(rtc_read() ? "ok 20" : "INVALID, last 20");
    number(rtc.year);
    ch('-');
    number(rtc.month);
    ch('-');
    number(rtc.day);
    ch(' ');
    number(rtc.hour);
    ch(':');
    number(rtc.min);
    ch(':');
    number(rtc.sec);
    text(" SET=");
    ch(KEY_SET ? '0' : '1');
    text(" P1M1/0=");
    hex(P1M1);
    hex(P1M0);
    text(" P3M1/0=");
    hex(P3M1);
    hex(P3M0);
    text("\r\n");
}

void main(void)
{
    static const __code char * const __code names[] = { "red", "green", "blue" };
    uint8_t d, c;
    uint16_t n;

    DISP_EN = 0;
    BUZZER = 1;
    RTC_CE = 0;
    RTC_SCLK = 0;
    DISP_CLK = 0;
    DISP_LE = 0;
    P1M1 = P1_ANALOG;
    P1M0 = P1_PUSHPULL;
    P3M1 = 0;
    P3M0 = P3_PUSHPULL;
    P5M1 = 0;
    P5M0 = 0x30;
#ifdef MCU_STC8G
    ADCCFG = 0x2F;
#else
    P1ASF = P1_ANALOG;
#endif
    ADC_CONTR = 0x80;

    /* UART1 8N1, 9600 baud from timer 2; timer 0 in 1T mode */
    T2H = (65536UL - FOSC / 4 / 9600) >> 8;
    T2L = (65536UL - FOSC / 4 / 9600) & 0xFF;
    AUXR = 0x95;
    SCON = 0x50;

    for (n = 0; n < 400; n++) {          /* 0.4 s beep: the program is running */
        BUZZER = !BUZZER;
        delay_ms(1);
    }
    BUZZER = 1;
    text("\r\n\r\nCAI-201 diagnostic, " MCU_NAME "\r\n");
    rtc_init();

    for (;;) {
        report();
        two_wire();
        text("\r\nshift-register display:\r\n");
        for (d = 0; d < 4; d++)
            for (c = 0; c < 3; c++) {
                show(d, c);
                text("digit ");
                ch('1' + d);
                ch(' ');
                text(names[c]);
                text("\r\n");
                delay_ms(500);
            }
        DISP_EN = 0;
    }
}
