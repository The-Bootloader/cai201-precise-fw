# Spoken prompts

**Off by default: the user found them not intelligible enough on the piezo buzzer.** Build with
`make VOICE=1` (STC8G and traditional UI only). This leaves out settings by light (docs/LIGHT.md).

User's decisions: prompts for the **menus and options only**, not the time; codec quality 1 (one
pulse), chosen from a listening test on the real clock; "correction", not "clock correction".

## How it works
- `src/celp.c`: decoder. 6.4 kHz; 10 reflection coefficients per 37.5 ms, and per 9.4 ms a pitch
  predictor plus one pulse. The encoder chose them by running the same arithmetic. Treble is
  emphasised to suit the buzzer.
- `src/voice.c`: queues up to two prompts and decodes whenever the main loop is idle (`voice_fill`).
- `src/hal.c`: 128-sample buffer, played by the Timer 1 interrupt as 19.2 kHz pulse width modulation.
- Words are stored once and prompts are pairs of words: 25 prompts from 24 words, about 10 s and 5,000 bytes.
- `VOICE=1` needs about 7 KB of
  flash and 640 bytes of XRAM. Elsewhere the calls in `voice.h` compile to nothing.

## Changing the prompts
Edit `PROMPTS` in `tools/voice/make_voice.py` (at most two words each), run
`tools/voice/make_voice.sh`, and use the `SAY_` names it generates. Previews: `toolchain/voice/wav/<speaker>/`.
A new word costs 130-300 bytes; a new combination of existing words costs 2.

## Speaker
`make flash VOICE=1` uses the male voice, `make flash VOICE=1 SPEAKER=female` the female one (`SPEAKERS` in
`make_voice.py`). stcgal reports the size while flashing: male 16684 bytes, female 16615.
The first female voice (espeak f3) sounded male to the user on the clock: its tone after coding
was close to the male voice's, and pitch lags under 50 samples could not be coded. Now: voice
"linda", about 213 Hz against 100 Hz, with lags from 22 samples.

Speed: the second speaker value is words per minute. The user asked for slower speech without more
space, so frames were lengthened from 200 to 240 samples (`SUB`) and speech slowed by 14%.

## History
1. LPC-10 (161 bytes/s) against a 4-bit recording (4,000 bytes/s): the user found the recording
   "much better", so the buzzer can carry speech and the codec was the limit.
2. The present codec with 1, 2 or 3 pulses (4.9, 6.0, 7.2 KB for the prompts): the user chose 1.

## Verified in the simulator
Every sample of 8 prompts equals the encoder's output, the buffer never runs dry in a prompt.

## Lessons
- A `__naked` assembler function must not use R registers: SDCC does not know they change and
  keeps variables in them across the call.
- Interrupt routines must not multiply 16-bit numbers: SDCC calls a library function that is not
  safe if the main program was in it. Check `call` in the `.asm` listing.
- Measure the decoder output directly. Correlating the PWM signal tops out at about 0.7.
