/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Display, timers, ADC, buzzer and buttons. */
#ifndef HAL_H
#define HAL_H
#include <stdint.h>

#define RED   1
#define GREEN 2
#define BLUE  4
#define WHITE 7

#define KEY_BIT_SET 1
#define KEY_BIT_UP  2

/* Written by the application. RGB display: scanned by the timer 0 interrupt.
   TM1650 display: sent by hal_tick, and disp_rgb is ignored.
   Segments: bit 0 = a .. bit 6 = g, bit 7 = dp. Colours: RED|GREEN|BLUE. */
extern volatile __data uint8_t disp_seg[4];
extern volatile __data uint8_t disp_rgb[4];

extern __bit hal_tm1650;                /* single-colour TM1650 display detected */

void hal_init(void);
uint8_t hal_tick(void);                /* 1 once for every 10 ms that has passed */
uint8_t hal_ms(uint8_t *in);           /* TCOMP: ticks counted (wraps), and *in = ms into the current one */
void hal_brightness(uint8_t level);    /* 1..3 */
void hal_tone(uint16_t hz);            /* 0 = silent; also ends PWM */
#ifdef VOICE
/* Sound samples: pulse width modulation from a buffer, CELP_RATE samples per second */
void hal_pwm_start(void);
uint8_t hal_pwm_room(void);            /* 1 = hal_pwm_put may be called */
uint8_t hal_pwm_empty(void);
void hal_pwm_put(uint8_t sample);
#endif
#ifdef REPORT
/* Serial output, 9600 baud, only with the TM1650 display: the other one needs timer 2. It shares
   its pin with the UP button, so a character may only be sent when ready: it is then finished
   before the next tick, when the buttons are read. */
uint8_t hal_serial_ready(void);       /* 0 = no, else the ms since the last tick, 1..7 */
void hal_serial_send(char c);
#endif
uint16_t hal_adc(uint8_t channel);     /* 0..1023 */
uint8_t hal_keys(void);                /* KEY_BIT_*, not debounced */

void timer0_isr(void) __interrupt(1) __using(1);
void timer1_isr(void) __interrupt(3) __using(2);
void timer2_isr(void) __interrupt(12);

#endif
