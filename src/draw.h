/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Composes the four digits. A user interface fills a frame with the draw_ functions (or seg[]
   directly) between draw_begin and draw_end; it never touches the display itself. */
#ifndef DRAW_H
#define DRAW_H
#include <stdint.h>

/* ---- Segment patterns ---- */
#define DP      0x80             /* digit 1: PM, 2: colon, 3: centre dash, 4: degree */
#define G_DASH  0x40
#define G_A     0x77
#define G_B     0x7C             /* lower-case b */
#define G_C     0x39
#define G_D     0x5E
#define G_E     0x79
#define G_F     0x71
#define G_G     0x3D
#define G_H     0x76
#define G_I     0x06
#define G_L     0x38
#define G_N     0x37
#define G_O     0x5C             /* lower-case o */
#define G_P     0x73
#define G_R     0x50             /* lower-case r */
#define G_S     0x6D
#define G_T     0x78             /* lower-case t */
#define G_U     0x3E
#define G_Z     0x5B

extern const __code uint8_t digits[10];

enum { PAGE_TIME, PAGE_TEMP, PAGE_DATE, PAGE_WEEK };

extern uint8_t seg[4];           /* the frame, blank after draw_begin */
extern uint8_t flash;            /* bit n: digit n flashes */
extern uint8_t color_page;       /* page whose colour applies (dC-1, RGB display only) */

void draw_begin(void);
void draw_end(void);             /* applies flashing and colours, then shows the frame */
void draw_all_lit(void);         /* shows everything at once; use without begin and end */
void draw_flash_restart(void);   /* keeps a value visible right after a key press */
void draw_tick(void);            /* every 10 ms */

void put2(uint8_t at, uint8_t v, uint8_t zero);      /* two digits; zero = show leading 0 */
void draw_time(uint8_t hour, uint8_t min, uint8_t colon);
void draw_date(void);
void draw_temp(void);
void draw_week(void);
void draw_page(uint8_t p);
void draw_on_off(uint8_t on);                        /* digits 1-2 */
void draw_choice(uint8_t first, uint8_t second, uint8_t n);   /* "dC- 3" style */

/* The clock's normal screen: cycles through the pages of the dP setting. */
void pages_restart(void);        /* back to the time */
void pages_tick(void);           /* every 100 ms */
void pages_draw(void);

#endif
