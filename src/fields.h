/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Shows and changes one setting at a time. A user interface decides which fields to offer,
   in what order, and how to move between them. */
#ifndef FIELDS_H
#define FIELDS_H
#include <stdint.h>
#include "settings.h"

enum {
    F_YEAR, F_MONTH, F_DAY, F_HOUR, F_MIN, F_H24, F_CHIME_FROM, F_CHIME_TO,
    F_ALARMS,                    /* number of alarms in use */
    F_ALARM,                     /* MAX_ALARMS x (on, hour, minute) */
    F_DAILY = F_ALARM + 3 * MAX_ALARMS, F_AUTO, F_BRIGHT, F_TEMP, F_UNIT, F_COLOR,
    F_TUNE, F_VOICE, F_CORR, F_CORR_FINE, F_T0, F_DST, F_PAGES, F_END
};

#define F_ALARM_HOUR(n) (F_ALARM + 3 * (n) + 1)
#define F_ALARM_MIN(n)  (F_ALARM + 3 * (n) + 2)

extern uint8_t field_id;

void field_select(uint8_t id);
void field_next(void);           /* next one that applies to this clock; F_END after the last */
void field_draw(void);
#ifdef VOICE
uint8_t field_prompt(void);      /* its spoken name, a SAY_ value */
#else
#define field_prompt() SAY_NOTHING
#endif
void field_up(void);             /* next value */

#endif
