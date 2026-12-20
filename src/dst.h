/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Daylight saving time: moves the clock by an hour on the dates of the chosen schedule.
   docs/DST.md. Only with DST defined (see Makefile). */
#ifndef DST_H
#define DST_H
#include <stdint.h>

#define DST_MAX 10               /* cfg.dst: 0 = off, else a schedule 1..DST_MAX */

#ifdef DST
extern const __code uint8_t dst_rules[DST_MAX][8];       /* [0] and [1]: name, as segments */

void dst_set(void);              /* after setting the time, the date or the schedule: rtc is right
                                    as it is, so finds out whether that is summer time */
void dst_check(void);            /* every minute and at start: changes rtc and the clock chip when due */
#else
#define dst_set() ((void)0)
#define dst_check() ((void)0)
#endif

#endif
