/* SPDX-FileCopyrightText: 2026 The Bootloader */
/* SPDX-License-Identifier: Apache-2.0 */
/* Real-time speech decoder: 6.4 kHz, 10 reflection coefficients per frame and,
   per quarter of a frame, a pitch predictor and a pulse. Bit format: tools/voice/make_voice.py (encode). */
#include "celp.h"
#include "celp_tables.h"

#define ORDER 10

static __idata int b[ORDER + 1];
static __idata signed char k[ORDER];
static __xdata int exc[256];             /* excitation history, a ring */
static uint8_t at;                       /* next sample in exc */
static uint8_t left;                     /* samples left in the subframe */
static uint8_t sub_left;
static const __code uint8_t *src;
static uint8_t bitpos;
static __data signed char mk;

/* (x * mk) / 128, rounded toward zero. Uses no R registers: the compiler cannot see what a
   naked function changes, and would keep variables in them across the call. */
static __data uint8_t m0, m1;

static int mul(int x) __naked
{
    (void)x;
    __asm
        mov  a, dph
        xrl  a, _mk
        mov  c, acc.7
        mov  f0, c              ; sign of the result
        mov  a, dph
        jnb  acc.7, 1$
        clr  c                  ; x = -x
        clr  a
        subb a, dpl
        mov  dpl, a
        clr  a
        subb a, dph
        mov  dph, a
    1$: mov  a, _mk
        jnb  acc.7, 2$
        cpl  a
        inc  a
    2$: mov  _m1, a
        mov  b, dpl
        mul  ab                 ; low product in b:a
        rlc  a
        mov  a, b
        mov  psw.1, c            ; user flag F1
        mov  _m0, a
        mov  a, _m1
        mov  b, dph
        mul  ab
        add  a, _m0              ; b:a = product >> 8, F1 = the next bit
        mov  _m0, a
        clr  a
        addc a, b
        mov  _m1, a
        mov  c, psw.1
        mov  a, _m0
        rlc  a
        mov  dpl, a
        mov  a, _m1
        rlc  a
        mov  dph, a
        jnb  f0, 3$
        clr  c
        clr  a
        subb a, dpl
        mov  dpl, a
        clr  a
        subb a, dph
        mov  dph, a
    3$: ret
    __endasm;
}

static uint8_t bits(uint8_t n)
{
    uint8_t v = 0;

    while (n--) {
        v <<= 1;
        if (*src & (0x80 >> bitpos))
            v |= 1;
        if (++bitpos == 8) {
            bitpos = 0;
            src++;
        }
    }
    return v;
}

static void coefficients(void)
{
    const __code signed char *t = ktab;
    uint8_t i;

    for (i = 0; i < ORDER; i++) {
        k[i] = t[bits(kbits[i])];
        t += 1 << kbits[i];
    }
}

static void subframe(void)
{
    uint8_t i, from = at, p = at;
    int g;

    mk = ltp[bits(2)];
    if (mk)
        from -= LAG0 + bits(6);
    for (i = SUB; i; i--) {
        exc[p] = mk ? mul(exc[from]) : 0;
        p++;
        from++;
    }
    g = gains[bits(5)];
    for (i = PULSES; i; i--) {
        p = at + bits(6);
        if (bits(1))
            exc[p] -= g;
        else
            exc[p] += g;
    }
}

void celp_start(const __code uint8_t *word)
{
    uint8_t i = 0;

    src = word;
    bitpos = 0;
    left = 0;
    sub_left = 0;
    do
        exc[i] = 0;
    while (++i);
    for (i = 0; i <= ORDER; i++)
        b[i] = 0;
}

int celp_sample(void)
{
    int u;
    uint8_t i;

    if (!left) {
        if (!sub_left) {
            coefficients();
            sub_left = 4;
        }
        sub_left--;
        subframe();
        left = SUB;
    }
    left--;
    u = exc[at++];
    i = ORDER;
    do {
        i--;
        mk = k[i];
        u -= mul(b[i]);
        b[i + 1] = b[i] + mul(u);
    } while (i);
    b[0] = u;
    return u;
}
