#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 The Bootloader
# SPDX-License-Identifier: Apache-2.0
"""Generates the spoken prompts: src/voice_prompts.h and src/speech/<speaker>/. See docs/AUDIO.md.
Multi-pulse speech coding with a pitch predictor. The encoder picks each excitation by running
the decoder's own integer arithmetic (src/celp.c). Run it with tools/voice/make_voice.sh.
Usage: make_voice.py <source folder> <folder for .wav previews>"""
import os, subprocess, sys
import numpy as np
from scipy.io import wavfile
from scipy.signal import lfilter, resample_poly

ORDER = 10
KBITS = [5, 5, 4, 4, 4, 4, 4, 3, 3, 3]
LTP = [0, 45, 83, 115]                    # pitch predictor gains / 128
GAINS = [int(round(g)) for g in np.geomspace(40, 6000, 32)]
PEAK = 7000

FS = 6400
SUB = 60                                  # samples, at most 64. Longer = fewer bytes, less accurate
N = 4 * SUB                               # frame: 37.5 ms
WORD_GAP = 200                            # as in src/voice.c; only for the previews

PULSES = 1                                # per subframe; the user chose 1 from a listening test

# Prompts are built from words, so shared ones are stored once.
PROMPTS = ["set clock", "set alarm", "options", "hour", "minute", "year", "month", "day",
           "alarm on", "alarm off", "snooze", "saved", "clock display", "chime start", "chime end",
           "alarms", "alarm day", "automatic brightness", "brightness", "temperature",
           "temperature display", "melody", "voice", "correction", "display"]
# make SPEAKER=...: espeak-ng voice, speed, and the shortest pitch lag in samples (lag = this + 6 bits)
SPEAKERS = {"male": ("en-us", 150, 50), "female": ("en-us+linda", 172, 22)}
WORDS = list(dict.fromkeys(w for p in PROMPTS for w in p.split()))

def speak(text, speaker):
    w = sys.argv[2] + "/_w.wav"
    subprocess.run([os.environ.get("ESPEAK", "espeak-ng"), "-v", SPEAKERS[speaker][0], "-s", str(SPEAKERS[speaker][1]), "-w", w, text], check=True)
    _, x = wavfile.read(w)
    x = resample_poly(x.astype(float), FS // 50, 441)
    loud = np.flatnonzero(np.abs(x) > 0.03 * np.abs(x).max())
    x = x[loud[0]:loud[-1] + 1]
    x = lfilter([1, -0.9375], [1], x)     # treble emphasis: suits the buzzer, never undone
    return x / np.abs(x).max() * PEAK

def mul(x, k): return (abs(x) * abs(k) >> 7) * (1 if (x < 0) == (k < 0) else -1)

def lattice(exc, k, b):
    """Integer synthesis filter, as in the decoder. Changes the state b."""
    out = []
    for u in exc:
        u = int(u)
        for i in range(ORDER - 1, -1, -1):
            u -= mul(b[i], k[i]); b[i + 1] = b[i] + mul(u, k[i])
        b[0] = u; out.append(u)
    return np.array(out, float)

def reflection(x):
    w = x * np.hamming(len(x)); r = np.correlate(w, w, "full")[len(x) - 1:len(x) + ORDER]
    r = r * np.exp(-0.5 * (0.02 * np.arange(ORDER + 1)) ** 2); r[0] = r[0] * 1.001 + 1e-6
    a, err, ks = np.array([1.0]), r[0], []
    for i in range(1, ORDER + 1):
        k = -np.dot(a, r[i:0:-1][:len(a)]) / err
        a = np.append(a, 0) + k * np.append(a, 0)[::-1]; err *= 1 - k * k; ks.append(k)
    return np.array(ks)

def to_a(k):
    a = np.array([1.0])
    for v in k: a = np.append(a, 0) + v / 128 * np.append(a, 0)[::-1]
    return a

def book(v, bits):
    c = np.quantile(v, (np.arange(1 << bits) + .5) / (1 << bits))
    for _ in range(60):
        i = np.abs(v[:, None] - c).argmin(1)
        c = np.array([v[i == j].mean() if (i == j).any() else c[j] for j in range(len(c))])
    return np.clip(np.round(np.sort(c) * 128), -126, 126).astype(int)

def frames(x):
    x = np.append(x, np.zeros(-len(x) % N)); pad = np.concatenate([np.zeros(N // 4), x, np.zeros(N // 4)])
    return x, [pad[s:s + N + N // 2] for s in range(0, len(x), N)]

def repeat(past, lags, gain):
    """Pitch predictor for all lags. Short lags repeat what this subframe has just produced."""
    buf = np.hstack([np.tile(past, (len(lags), 1)), np.zeros((len(lags), SUB))]); row = np.arange(len(lags))
    for n in range(256, 256 + SUB):
        v = buf[row, n - lags]; buf[row, n] = np.sign(v) * (np.abs(v).astype(int) * gain >> 7)
    return buf[:, 256:]

def encode(x, books, P, lag0):
    x, wins = frames(x); bits = []; b = [0] * (ORDER + 1); past = np.zeros(256); out = []
    put = lambda v, n: bits.extend((int(v) >> i) & 1 for i in range(n - 1, -1, -1))
    for f, win in enumerate(wins):
        ks = reflection(win)
        q = [int(np.abs(books[i] - ks[i] * 128).argmin()) for i in range(ORDER)]
        k = [int(books[i][q[i]]) for i in range(ORDER)]
        for i in range(ORDER): put(q[i], KBITS[i])
        a = to_a(k); aw = a * 0.8 ** np.arange(ORDER + 1)
        imp = np.zeros(SUB); imp[0] = 1
        h = lfilter([1], aw, imp)                          # weighted synthesis response
        H = np.array([np.append(np.zeros(p), h[:SUB - p]) for p in range(SUB)])
        E = (H ** 2).sum(1)
        for s in range(0, N, SUB):
            want = x[f * N + s:f * N + s + SUB]
            rest = lattice(np.zeros(SUB), k, list(b))      # ringing of the filter
            t = lfilter(a, aw, want - rest)
            best = None
            # joint choice of pitch lag, its gain and the pulses: keep the few best lags
            cand = [(0, 0, 0.0)]
            lags = lag0 + np.arange(64)
            V = {gi: repeat(past, lags, LTP[gi]) for gi in (1, 2, 3)}
            fit = []
            for gi in V:
                err = ((t - lfilter([1], aw, V[gi], axis=1)) ** 2).sum(1)
                fit += [(e, int(li), gi) for li, e in enumerate(err)]
            cand += [(li, gi, 0.0) for _, li, gi in sorted(fit)[:16]]
            for li, gi, _ in cand:
                base = V[gi][li] if gi else np.zeros(SUB)
                r0 = t - lfilter([1], aw, base); r = r0.copy(); pos = []; sg = []
                for _ in range(P):
                    c2 = H @ r; score = c2 ** 2 / E; score[pos] = -1
                    p = int(score.argmax()); pos.append(p); sg.append(1 if c2[p] >= 0 else -1)
                    S = np.array([H[j] * v for j, v in zip(pos, sg)]).sum(0)
                    g = max(0, S @ r0 / (S @ S + 1e-9)); r = r0 - g * S
                gq = int(np.abs(np.log(np.array(GAINS) / max(g, 1))).argmin())
                err = ((r0 - GAINS[gq] * S) ** 2).sum()
                if best is None or err < best[0]: best = (err, li, gi, gq, pos, sg, base)
            _, li, gi, gq, pos, sg, base = best
            put(gi, 2)
            if gi: put(li, 6)
            put(gq, 5)
            for p, v in sorted(zip(pos, sg)): put(p, 6); put(v < 0, 1)
            exc = base.copy()
            for p, v in zip(pos, sg): exc[p] += v * GAINS[gq]
            past = np.append(past, exc)[-256:]
            out.append(lattice(exc, k, b))
    return bits, np.concatenate(out), x

def pack(bits):
    bits = bits + [0] * (-len(bits) % 8)
    return [int("".join(map(str, bits[i:i + 8])), 2) for i in range(0, len(bits), 8)]

def main(speaker):
    src, out = sys.argv[1:3]; audio = {w: speak(w, speaker) for w in WORDS}
    ks = np.array([reflection(w) for x in audio.values() for w in frames(x)[1] if np.abs(w).max() > 200])
    books = [book(ks[:, i], KBITS[i]) for i in range(ORDER)]
    enc = {w: encode(x, books, PULSES, SPEAKERS[speaker][2]) for w, x in audio.items()}
    data = {w: pack(e[0]) for w, e in enc.items()}
    note = "/* SPDX-FileCopyrightText: 2026 The Bootloader */\n/* SPDX-License-Identifier: Apache-2.0 */\n/* Generated by tools/voice/make_voice.py. Do not edit. */\n"
    with open(f"{src}/voice_prompts.h", "w") as f:
        f.write(note + "enum {\n" + "".join(f"    SAY_{p.upper().replace(' ', '_')},\n" for p in PROMPTS) + "    SAY_NOTHING\n};\n")
    with open(f"{src}/speech/{speaker}/celp_tables.h", "w") as f:
        arr = lambda n, t, v: f.write(f"static const __code {t} {n}[] = {{ {', '.join(map(str, v))} }};\n")
        f.write(note + f"#define PULSES {PULSES}\n#define LAG0   {SPEAKERS[speaker][2]}\n#define SUB    {SUB}\n")
        arr("kbits", "uint8_t", KBITS); arr("ktab", "int8_t", np.concatenate(books))
        arr("ltp", "int8_t", LTP); arr("gains", "uint16_t", GAINS)
    with open(f"{src}/speech/{speaker}/voice_data.h", "w") as f:
        arr = lambda n, t, v: f.write(f"static const __code {t} {n}[] = {{ {', '.join(map(str, v))} }};\n")
        f.write(note + f"#define FRAME_SAMPLES {N}\n")
        for w in WORDS: arr(f"w_{w}", "uint8_t", data[w])
        f.write(f"static const __code uint8_t * const __code words[] = {{ {', '.join('w_' + w for w in WORDS)} }};\n")
        arr("word_frames", "uint8_t", [len(enc[w][2]) // N for w in WORDS])
        f.write("/* Two words per prompt */\n#define NO_WORD 255\n")
        pairs = [([WORDS.index(w) for w in p.split()] + [255])[:2] for p in PROMPTS]
        f.write(f"static const __code uint8_t prompts[][2] = {{ {', '.join('{ %d, %d }' % tuple(q) for q in pairs)} }};\n")
    for p in PROMPTS:
        x = np.concatenate([np.append(enc[w][1], np.zeros(WORD_GAP)) for w in p.split()])
        wavfile.write(f"{out}/{speaker}/{p.replace(' ', '_')}.wav", FS, np.clip(x * 4, -32000, 32000).astype(np.int16))
    print(f"{speaker}: {len(PROMPTS)} prompts, {len(WORDS)} words, {sum(map(len, audio.values())) / FS:.1f} s, "
          f"{sum(map(len, data.values()))} bytes of speech")

if __name__ == "__main__":
    for s in SPEAKERS: main(s)
