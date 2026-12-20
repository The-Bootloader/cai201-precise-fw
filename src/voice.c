/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "hal.h"
#include "celp.h"
#include "settings.h"
#include "music.h"
#include "voice.h"
#include "voice_data.h"

#define MIDDLE     128           /* silence; the pulse width is proportional to the sample */
#define FADE       32            /* samples to move between off and MIDDLE, against clicks */
#define WORD_GAP   200           /* samples */
#define PROMPT_GAP 1000

static __xdata uint8_t queue[4];         /* words still to say, NO_WORD = none */
static uint8_t next;             /* position in queue */
static uint16_t gap, left;       /* samples left of a pause and of the current word */
static uint8_t fade;
static __bit playing, ending;

void voice_stop(void)
{
    if (playing) {
        playing = 0;
        hal_tone(0);
    }
}

void voice_say(uint8_t first, uint8_t second)
{
    music_stop();                        /* also stops the prompt being spoken */
    if (cfg.mute)
        return;
    queue[0] = prompts[first][0];
    queue[1] = prompts[first][1];
    queue[2] = NO_WORD;
    queue[3] = NO_WORD;
    if (second != SAY_NOTHING) {
        queue[2] = prompts[second][0];
        queue[3] = prompts[second][1];
    }
    next = 0;
    left = 0;
    gap = 0;
    fade = 0;
    ending = 0;
    playing = 1;
    hal_pwm_start();
}

static uint8_t next_sample(void)
{
    int v;

    if (ending)
        return --fade * (MIDDLE / FADE);
    if (fade < FADE)
        return fade++ * (MIDDLE / FADE);
    if (gap) {
        gap--;
        return MIDDLE;
    }
    left--;
    v = celp_sample() >> 5;
    if (v > 127)
        v = 127;
    if (v < -128)
        v = -128;
    return (uint8_t)(v + MIDDLE);
}

/* Moves on to the next word; sets ending after the last. */
static void next_word(void)
{
    uint8_t w;

    while (next < 4) {
        w = queue[next++];
        if (w != NO_WORD) {
            celp_start(words[w]);
            left = (uint16_t)word_frames[w] * FRAME_SAMPLES;
            if (next > 1)
                gap = next == 3 ? PROMPT_GAP : WORD_GAP;
            return;
        }
    }
    ending = 1;
}

void voice_fill(void)
{
    if (!playing || !hal_pwm_room())
        return;
    if (ending && !fade) {
        if (hal_pwm_empty())
            voice_stop();
        return;
    }
    if (!left && !ending)
        next_word();
    hal_pwm_put(next_sample());
}
