/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
#include "hal.h"
#include "music.h"
#include "voice.h"

/* Semitones from C5 (523 Hz), a range small passive buzzers reproduce well */
enum { C, Cs, D, Ds, E, F, Fs, G, Gs, A, As, B, C2, Cs2, D2, Ds2, E2, CHIME_NOTE, REST };
#define END 0xFF

static const __code uint16_t freq[] = {
    523, 554, 587, 622, 659, 698, 740, 784, 831, 880, 932, 988,
    1047, 1109, 1175, 1245, 1319, 2000, 0
};

/* Pairs of note and length; lengths are in units of unit[tune] ticks */
static const __code uint8_t elise[] = {
    E2,1, Ds2,1, E2,1, Ds2,1, E2,1, B,1, D2,1, C2,1, A,3, C,1, E,1, A,1, B,3, E,1, Gs,1, B,1, C2,3,
    E,1, E2,1, Ds2,1, E2,1, Ds2,1, E2,1, B,1, D2,1, C2,1, A,3, C,1, E,1, A,1, B,3, E,1, C2,1, B,1,
    A,4, REST,4, END
};
static const __code uint8_t joy[] = {
    E,2, E,2, F,2, G,2, G,2, F,2, E,2, D,2, C,2, C,2, D,2, E,2, E,3, D,1, D,4,
    E,2, E,2, F,2, G,2, G,2, F,2, E,2, D,2, C,2, C,2, D,2, E,2, D,3, C,1, C,4, REST,4, END
};
static const __code uint8_t toreador[] = {
    C2,4, D2,3, C2,1, A,4, A,4, A,3, G,1, A,3, As,1, A,8,
    As,4, G,3, C2,1, A,8, F,4, D,3, G,1, C,8, REST,4, END
};
static const __code uint8_t twinkle[] = {
    C,2, C,2, G,2, G,2, A,2, A,2, G,4, F,2, F,2, E,2, E,2, D,2, D,2, C,4,
    G,2, G,2, F,2, F,2, E,2, E,2, D,4, G,2, G,2, F,2, F,2, E,2, E,2, D,4,
    C,2, C,2, G,2, G,2, A,2, A,2, G,4, F,2, F,2, E,2, E,2, D,2, D,2, C,4, REST,4, END
};
static const __code uint8_t jacques[] = {
    F,2, G,2, A,2, F,2, F,2, G,2, A,2, F,2, A,2, As,2, C2,4, A,2, As,2, C2,4,
    C2,1, D2,1, C2,1, As,1, A,2, F,2, C2,1, D2,1, C2,1, As,1, A,2, F,2,
    F,2, C,2, F,4, F,2, C,2, F,4, REST,4, END
};
static const __code uint8_t westminster[] = {
    F,2, A,2, G,2, C,4, F,2, G,2, A,2, F,4, A,2, F,2, G,2, C,4, C,2, G,2, A,2, F,4, REST,6, END
};
static const __code uint8_t four_beeps[] = {
    CHIME_NOTE,1, REST,1, CHIME_NOTE,1, REST,1, CHIME_NOTE,1, REST,1, CHIME_NOTE,1, REST,6, END
};
static const __code uint8_t slow_beep[] = { CHIME_NOTE,2, REST,10, END };
static const __code uint8_t ding_dong[] = { E2,4, C2,7, REST,10, END };
static const __code uint8_t chime[] = { CHIME_NOTE,1, REST,1, CHIME_NOTE,1, END };

static const __code uint8_t * const __code tunes[] = {
    elise, joy, toreador, twinkle, jacques, westminster, four_beeps, slow_beep, ding_dong, chime
};
static const __code uint8_t unit[] = { 18, 22, 13, 22, 22, 30, 9, 10, 12, 12 };

static const __code uint8_t *pos;
static __idata uint8_t cur, loop, left, playing;

static void next_note(void)
{
    uint8_t n = *pos;

    if (n == END) {
        if (!loop) {
            music_stop();
            return;
        }
        pos = tunes[cur];
        n = *pos;
    }
    hal_tone(freq[n]);
    left = pos[1] * unit[cur];
    pos += 2;
}

void music_play(uint8_t tune, uint8_t repeat)
{
    voice_stop();
    cur = tune;
    loop = repeat;
    playing = 1;
    pos = tunes[tune];
    next_note();
}

void music_stop(void)
{
    playing = 0;
    voice_stop();
    hal_tone(0);
}

void music_tick(void)
{
    if (!playing)
        return;
    left--;
    if (left == 2)
        hal_tone(0);             /* short gap, so repeated notes stay distinct */
    else if (!left)
        next_note();
}
