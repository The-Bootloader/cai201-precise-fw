/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Registers, pins and tuning constants. Pin tables: docs/HARDWARE.md */
#ifndef BOARD_H
#define BOARD_H
#include <stdint.h>

/* Must match the -t trim value in tools/flash.sh */
#define FOSC 22118400UL

__sfr __at(0x89) TMOD;
__sfr __at(0x8A) TL0;
__sfr __at(0x8B) TL1;
__sfr __at(0x8C) TH0;
__sfr __at(0x8D) TH1;
__sfr __at(0x8E) AUXR;
__sfr __at(0x90) P1;
__sfr __at(0x98) SCON;
__sfr __at(0x99) SBUF;
__sfr __at(0x91) P1M1;
__sfr __at(0x92) P1M0;
__sfr __at(0xAF) IE2;
__sfr __at(0xB0) P3;
__sfr __at(0xB1) P3M1;
__sfr __at(0xB2) P3M0;
__sfr __at(0xBC) ADC_CONTR;
__sfr __at(0xBD) ADC_RES;
__sfr __at(0xBE) ADC_RESL;
__sfr __at(0xC1) WDT_CONTR;
__sfr __at(0xC8) P5;
__sfr __at(0xC9) P5M1;
__sfr __at(0xCA) P5M0;
__sfr __at(0xD6) T2H;
__sfr __at(0xD7) T2L;

__sbit __at(0x8C) TR0;
__sbit __at(0x8E) TR1;
__sbit __at(0x99) TI;
__sbit __at(0xA9) ET0;
__sbit __at(0xAB) ET1;
__sbit __at(0xAF) EA;
__sbit __at(0xBB) PT1;

#define AUXR_T0_1T  0x80
#define AUXR_S1_T2  0x01      /* timer 2 sets the baud rate of the serial port */
#define AUXR_T1_1T  0x40
#define AUXR_T2_RUN 0x10
#define AUXR_T2_1T  0x04
#define IE2_ET2     0x04

/* Same on both MCUs */
__sbit __at(0xB0) KEY_SET;   /* P3.0, low when pressed */
__sbit __at(0xB1) KEY_UP;    /* P3.1, low when pressed */
__sbit __at(0xB2) BUZZER;    /* P3.2, low = current through the buzzer */
__sbit __at(0xB3) RTC_SCLK;  /* P3.3 */
__sbit __at(0xCC) DISP_D0;   /* P5.4 */
__sbit __at(0xCD) DISP_D1;   /* P5.5 */

#if defined(MCU_STC8G)

__sfr __at(0xBA) P_SW2;
__sfr __at(0xDE) ADCCFG;
#define P5PU (*(volatile __xdata uint8_t *)0xFE15)   /* needs P_SW2 bit 7 */
__sbit __at(0x90) DISP_SDI;  /* P1.0 */
__sbit __at(0x91) DISP_EN;   /* P1.1 */
__sbit __at(0xB7) DISP_CLK;  /* P3.7 */
__sbit __at(0xB6) DISP_LE;   /* P3.6 */
__sbit __at(0xB4) RTC_IO;    /* P3.4 */
__sbit __at(0xB5) RTC_CE;    /* P3.5 */
#define ADC_CH_TEMP  6
#define ADC_CH_LIGHT 7
#define ADC_CH_REF   15      /* internal 1.19 V reference */
#define P1_PUSHPULL  0x03
#define P1_ANALOG    0xC0
#define P3_PUSHPULL  0xEC

#elif defined(MCU_STC15W)

__sfr __at(0x9D) P1ASF;
__sbit __at(0x92) DISP_SDI;  /* P1.2 */
__sbit __at(0x93) DISP_EN;   /* P1.3 */
__sbit __at(0x91) DISP_CLK;  /* P1.1 */
__sbit __at(0x90) DISP_LE;   /* P1.0 */
__sbit __at(0xB6) RTC_IO;    /* P3.6 */
__sbit __at(0xB7) RTC_CE;    /* P3.7 */
#define ADC_CH_TEMP  4
#define ADC_CH_LIGHT 5
#define P1_PUSHPULL  0x0F
#define P1_ANALOG    0x30
#define P3_PUSHPULL  0x8C

#else
#error "define MCU_STC8G or MCU_STC15W"
#endif

/* RGB display: lit time of each 1 ms digit slot, in microseconds (keep below about 930) */
#define ON_US_LOW   40
#define ON_US_MID   200
#define ON_US_HIGH  900

/* TM1650 control byte: bits 6-4 = brightness (1..7, 0 = 8, the brightest), bit 0 = on */
#define TM1650_OFF   0x00
#define TM1650_LOW   0x11
#define TM1650_MID   0x31
#define TM1650_HIGH  0x01

/* Automatic brightness: light reading, 0 = bright .. 1023 = dark. Lower values dim sooner.
   The level drops at threshold + HYST and rises again at threshold - HYST.
   The user's lit room reads about 265. */
#define LIGHT_MID   350
#define LIGHT_DARK  550
#define LIGHT_HYST  30

#endif
