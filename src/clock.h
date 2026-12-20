/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* The clock itself, independent of the user interface: alarms, hourly report, snooze,
   time correction, temperature and brightness. */
#ifndef CLOCK_H
#define CLOCK_H
#include <stdint.h>

void clock_init(void);
/* Setting the time never sets off an alarm. */
void clock_set_time(void);       /* writes rtc to the clock chip */
void clock_read(void);           /* every 10 ms: reads the time, applies the daily correction */
void clock_factory_time(void);   /* 2019-01-01 07:59:50 */
void clock_tick(uint8_t events); /* every 100 ms; events = 0 holds back alarms, the hourly
                                    report, the daily correction and daylight saving, for while the user is changing settings */
int clock_temperature(void);     /* corrected, in the selected unit, rounded */

/* Read only, for report.c */
extern __idata uint8_t clock_phase;              /* 10 ms steps since the second changed */
extern __idata uint16_t clock_temp, clock_light; /* smoothed ADC readings x 16 */
extern __idata uint8_t clock_level;              /* automatic brightness, 1..3 */
extern __xdata int16_t clock_comp;               /* correction for the temperature so far, 0.01 s per day */
extern __xdata int32_t clock_corrected;          /* sum of the daily corrections since start, 0.01 s */
extern __idata uint8_t clock_snooze;             /* minutes left */

uint8_t alarm_ringing(void);
uint8_t alarm_snoozing(void);
void alarm_stop(void);           /* also cancels a snooze */
void alarm_snooze(void);

#endif
