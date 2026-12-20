/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Background tune player. */
#ifndef MUSIC_H
#define MUSIC_H
#include <stdint.h>

#define ALARM_TUNES 9            /* tunes 0..8 are the alarm melodies dU-1..9 */
#define TUNE_CHIME  9            /* hourly report */

void music_play(uint8_t tune, uint8_t repeat);
void music_stop(void);
void music_tick(void);           /* call every 10 ms */

#endif
