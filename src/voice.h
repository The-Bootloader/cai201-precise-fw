/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Spoken prompts, played in the background. Without VOICE (see Makefile) these do nothing.
   Melodies, alarms and music_stop() silence the voice. */
#ifndef VOICE_H
#define VOICE_H
#include <stdint.h>
#include "voice_prompts.h"       /* SAY_... */

#ifdef VOICE
void voice_say(uint8_t first, uint8_t second);       /* second may be SAY_NOTHING */
void voice_stop(void);
void voice_fill(void);           /* call whenever there is nothing else to do */
#else
#define voice_say(first, second) ((void)0)
#define voice_stop() ((void)0)
#define voice_fill() ((void)0)
#endif

#endif
