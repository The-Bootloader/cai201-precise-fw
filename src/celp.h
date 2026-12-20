/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CELP_H
#define CELP_H
#include <stdint.h>

#define CELP_RATE  6400          /* samples per second; hal.c plays at this rate */

void celp_start(const __code uint8_t *word);
int celp_sample(void);           /* call exactly FRAME_SAMPLES (voice_data.h) times per frame of the word */

#endif
