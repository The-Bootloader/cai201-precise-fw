/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "board.h"
#include "hal.h"
#include "tm1650.h"
#include "celp.h"

#define T0_RELOAD  (65536UL - FOSC / 1000)            /* 1 ms digit slot */
#define BAUD 9600UL
#define ON_RELOAD(us) (65536UL - (FOSC / 1000) * (us) / 1000)

volatile __data uint8_t disp_seg[4];
volatile __data uint8_t disp_rgb[4];
__bit hal_tm1650;
static volatile __data uint8_t ticks;                  /* 10 ms ticks, written by the ISR only */
static volatile __data uint8_t on_h, on_l;             /* timer 2 reload = lit time */
static __data uint8_t digit;
static volatile __data uint8_t ms;

/* Data is sampled on the rising clock edge, MSB first. The pins are only rated for about
   12 MHz, so one-cycle (45 ns) pulses are too short: stretch each one to about 270 ns. */
#define NOP() __asm__("nop")
#define PULSE() NOP(); NOP(); NOP(); NOP(); NOP()
#define SHIFT_BIT(v, mask) DISP_SDI = ((v) & (mask)) != 0; PULSE(); DISP_CLK = 1; PULSE(); DISP_CLK = 0
#define SHIFT_BYTE(v) \
    SHIFT_BIT(v, 0x80); SHIFT_BIT(v, 0x40); SHIFT_BIT(v, 0x20); SHIFT_BIT(v, 0x10); \
    SHIFT_BIT(v, 0x08); SHIFT_BIT(v, 0x04); SHIFT_BIT(v, 0x02); SHIFT_BIT(v, 0x01)

/* Every 1 ms: count time and, on the RGB display, show the next digit. Timer 2 ends its lit time. */
void timer0_isr(void) __interrupt(1) __using(1)
{
    static __data uint8_t seg, rgb, out;

    if (++ms == 10) {
        ms = 0;
        ticks++;
    }
    if (hal_tm1650)
        return;

    DISP_EN = 0;
    AUXR &= ~AUXR_T2_RUN;

    digit = (digit + 1) & 3;
    seg = disp_seg[digit];
    rgb = disp_rgb[digit];

    out = 0;                     SHIFT_BYTE(out);      /* U3 upper half: unused */
    if (rgb & BLUE) out = seg;   SHIFT_BYTE(out);
    out = 0;
    if (rgb & GREEN) out = seg;  SHIFT_BYTE(out);
    out = 0;
    if (rgb & RED) out = seg;    SHIFT_BYTE(out);

    PULSE();
    DISP_LE = 1;
    PULSE();
    DISP_LE = 0;
    DISP_D0 = digit & 1;
    DISP_D1 = (digit & 2) != 0;

    PULSE();

    T2H = on_h;
    T2L = on_l;
    DISP_EN = 1;
    AUXR |= AUXR_T2_RUN;
}

#ifdef VOICE
/* Carrier at 3 times the sample rate, 19.2 kHz. The shortest pulse must be longer than the
   interrupt routine. */
#define CARRIER   (FOSC / CELP_RATE / 3)
#define PULSE_MIN 190
#define RING      128                                  /* samples: 20 ms */

static __xdata uint8_t ring[RING];
static volatile __data uint8_t ring_rd, ring_wr;
static __bit pwm, pwm_on;
static __data uint8_t pwm_third, pwm_level;
#endif

/* Tone: two interrupts per period. Speech: two per carrier period, buzzer on and then off.
   Higher priority than the display for a clean sound, so it needs its own register bank. */
void timer1_isr(void) __interrupt(3) __using(2)
{
#ifdef VOICE
    if (pwm) {
        uint16_t t, w = pwm_level;

        /* Times 3 by adding: a 16-bit multiplication would call a library function, which is
           not safe in an interrupt. */
        w += w;
        w += pwm_level;

        /* A value written now sets the length of the period after the one just started. */
        if (pwm_on) {
            BUZZER = 1;
            pwm_on = 0;
            if (!--pwm_third) {
                pwm_third = 3;
                if (ring_rd != ring_wr) {
                    pwm_level = ring[ring_rd];
                    ring_rd = (ring_rd + 1) & (RING - 1);
                }
            }
            t = (0 - PULSE_MIN) - w;
        } else {
            BUZZER = 0;
            pwm_on = 1;
            t = (0 - (CARRIER - PULSE_MIN)) + w;
        }
        TL1 = (uint8_t)t;
        TH1 = t >> 8;
        return;
    }
#endif
    BUZZER = !BUZZER;
}

void timer2_isr(void) __interrupt(12)
{
    DISP_EN = 0;
    AUXR &= ~AUXR_T2_RUN;
}

void hal_init(void)
{
    uint8_t i;

    /* Safe levels first, then turn the pins into outputs. */
    DISP_EN = 0;
    BUZZER = 1;
    RTC_CE = 0;
    RTC_SCLK = 0;
    RTC_IO = 1;
    DISP_CLK = 0;
    DISP_LE = 0;
    KEY_SET = 1;
    KEY_UP = 1;

    P1M1 = P1_ANALOG;
    P1M0 = P1_PUSHPULL;
    P3M1 = 0;
    P3M0 = P3_PUSHPULL;
    hal_tm1650 = tm1650_detect();
    if (!hal_tm1650)
        P5M0 = 0x30;             /* RGB display: D0 and D1 are plain outputs */

#ifdef MCU_STC8G
    ADCCFG = 0x2F;               /* right-aligned result, slowest clock */
#else
    P1ASF = P1_ANALOG;           /* result is left-aligned by default */
#endif
    ADC_CONTR = 0x80;            /* power on; needs 1 ms before the first use */

    for (i = 0; i < 4; i++)
        disp_seg[i] = disp_rgb[i] = 0;
    hal_brightness(3);

    /* Timers 0 and 1: mode 0 = 16-bit auto-reload. Timer 2 has only that mode. */
    TMOD = 0x00;
    AUXR = (AUXR & 0x03) | AUXR_T0_1T | AUXR_T1_1T | AUXR_T2_1T;
    TL0 = T0_RELOAD & 0xFF;
    TH0 = T0_RELOAD >> 8;
    PT1 = 1;
    ET0 = 1;
    ET1 = 1;
#ifdef REPORT
    if (hal_tm1650) {
        T2H = (65536UL - FOSC / 4 / BAUD) >> 8;
        T2L = (65536UL - FOSC / 4 / BAUD) & 0xFF;
        AUXR |= AUXR_T2_RUN | AUXR_S1_T2;
        SCON = 0x40;             /* 8 data bits, no receiver: its pin is the SET button */
        TI = 1;
    } else
#endif
    IE2 |= IE2_ET2;
    TR0 = 1;
    EA = 1;

    WDT_CONTR = 0x37;            /* enable, clear, about 4.5 s */
}

static __data uint8_t seen;

uint8_t hal_tick(void)
{
    if (ticks == seen)
        return 0;
    seen++;                      /* a late caller catches up */
    WDT_CONTR = 0x37;
    if (hal_tm1650)
        tm1650_update();
    return 1;
}

#ifdef TCOMP
/* The 10 ms ticks as the interrupt counts them, whether handled yet or not, and the ms into the current one */
uint8_t hal_ms(uint8_t *in)
{
    uint8_t t;

    do {
        t = ticks;
        *in = ms;
    } while (t != ticks);
    return t;
}
#endif

#ifdef VOICE
void hal_pwm_start(void)
{
    hal_tone(0);
    ring_rd = 0;
    ring_wr = 0;
    pwm_level = 0;
    pwm_third = 3;
    pwm_on = 0;
    TL1 = 0;
    TH1 = 0xFC;
    pwm = 1;
    TR1 = 1;
}

uint8_t hal_pwm_room(void)
{
    return ((ring_wr + 1) & (RING - 1)) != ring_rd;
}

uint8_t hal_pwm_empty(void)
{
    return ring_wr == ring_rd;
}

void hal_pwm_put(uint8_t sample)
{
    ring[ring_wr] = sample;
    ring_wr = (ring_wr + 1) & (RING - 1);
}
#endif

#ifdef REPORT
uint8_t hal_serial_ready(void)
{
    uint8_t t = ms;              /* read once: the interrupt changes it */

    /* A character takes 1.04 ms. 0: a tick may have come since hal_tick looked.
       While UP is pressed, it holds the pin low. */
    return TI && t < 8 && KEY_UP ? t : 0;
}

void hal_serial_send(char c)
{
    TI = 0;
    SBUF = c;
}
#endif

void hal_brightness(uint8_t level)
{
    uint16_t r = ON_RELOAD(ON_US_HIGH);

    tm1650_brightness(level);
    if (level == 1)
        r = ON_RELOAD(ON_US_LOW);
    else if (level == 2)
        r = ON_RELOAD(ON_US_MID);
    ET0 = 0;
    on_h = r >> 8;
    on_l = (uint8_t)r;
    ET0 = 1;
}

void hal_tone(uint16_t hz)
{
    uint16_t r;

    TR1 = 0;
#ifdef VOICE
    pwm = 0;
#endif
    BUZZER = 1;
    if (!hz)
        return;
    r = (uint16_t)(65536UL - FOSC / 2 / hz);
    TL1 = (uint8_t)r;
    TH1 = r >> 8;
    TR1 = 1;
}

uint16_t hal_adc(uint8_t channel)
{
#ifdef MCU_STC8G
    ADC_CONTR = 0xC0 | channel;
    while (!(ADC_CONTR & 0x20))
        ;
    ADC_CONTR = 0x80 | channel;
    return ((uint16_t)(ADC_RES & 0x03) << 8) | ADC_RESL;
#else
    ADC_CONTR = 0x88 | channel;
    while (!(ADC_CONTR & 0x10))
        ;
    ADC_CONTR = 0x80 | channel;
    return ((uint16_t)ADC_RES << 2) | (ADC_RESL & 0x03);
#endif
}

uint8_t hal_keys(void)
{
    uint8_t k = 0;

    if (!KEY_SET)
        k |= KEY_BIT_SET;
    if (!KEY_UP)
        k |= KEY_BIT_UP;
    return k;
}
