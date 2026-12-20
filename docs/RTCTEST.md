# RTC test firmware

`src/rtctest.c`: a separate firmware that checks, on the actual clock chip, what the clock's sub-second timing
relies on. The chip on the board may not be a genuine DS1302, so its datasheet may not tell the truth.

## Use
1. `make rtc-test-flash` (replaces the clock firmware for now), then `make monitor`.
2. It beeps once at start. One round takes about 1.5 minutes and repeats every 30 s after that. At the end of a
   round: one long beep if everything is as expected, three short beeps if not.
3. `make flash` to put the clock firmware back. The settings are kept: the test never writes the chip's RAM.

The test sets nothing for good: each trial is undone, and the last line says how far the clock's time moved over
the whole test (a few ms if the chip behaves as expected). A chip that had stopped is started at 2026-01-01 12:00.

## What it measures
The MCU's timer is calibrated against 5 of the chip's own seconds, so all times are in ms of the chip, to about
0.05 ms. Each trial waits for a second to begin, writes at a chosen moment (100 to 900 ms later), and measures when
the next second comes. It uses the clock firmware's own functions (`ds1302.c`, built with `RTC_RAW`).

| Trial | Used by | Expected (DS1302 datasheet) |
|---|---|---|
| Seconds alone, same value and + 1 | nightly correction (`correct_time`) | restarts the second: next one 1000 ms after the write |
| All registers, burst | setting the time: page, buttons (`rtc_write`) | the same |
| Burst with 300 ms after the seconds byte | (information) | says when the restart happens: at the seconds byte (DS1302) or when the write ends |
| Hour alone, date alone | summer time (`dst.c`), date menu | second undisturbed: time moved 0 |
| Protection and charger | every power-on (`rtc_init`) | undisturbed |
| 300 ms of burst reads; 5 seconds of constant reading | normal running | undisturbed; seconds equal within 0.5 ms (the MCU's own oscillator jitters) |
| Halt (bit 7 of the seconds) at 100 to 900 ms, held 50 ms to 2.5 s, then restart | a way out if writes do not restart the second | a new second, always the same time after the restart (oscillator start-up), not on the old beat |

The halt trials are undone with a halt and a restart timed with the measured delay: the "time moved in all" line
then shows whether setting the time that way works.

"Time moved" is what the write did to the clock's time: a restart at 300 ms loses those 300 ms (-300), a + 1
written at 300 ms adds 700. For writes that must not restart it, 0.

## If it differs
- Second does not restart on writes: setting the time can leave the clock up to 1 s late, and the nightly
  correction only works in whole seconds. Fix in the firmware: write only right after the chip's own second begins
  (wait for it, then write the value + 1 at the right moment, as `undo()` in the test does).
- A write disturbs the second (hour, date, power-on): each such write shifts the time by a fraction of a second.
  Fix: do that write right after a second begins, and write the seconds again with it.

Not covered: whether the chip keeps running during a power cut (battery). Check that with `make drift`: note
"clock ahead", unplug for 30 s, compare.

## The user's clock (2026-12-20)
First run: writing the seconds does **not** restart the second, neither alone nor in a burst: the next second
always came on the old beat. Hour, date, protection, charger and reads leave it alone, as expected.
Second run, with halt trials: after a halt of 50 ms to 1 s, the restart began a new second, the first one
999.7 to 1000.1 ms later, whatever the old beat. After 2.5 s it came 1333 ms later: the crystal had stopped
ringing and needed time to start again.

Third run, with the fix (2026-12-20): all the firmware's writes as expected (next second 999.3 to 1000.0 ms
later), the plain write still does not restart the second (the chip is the same: the fix works). Its "-468 ms
in all" was the test's undo, fixed since. Offsets of about 0.5 ms throughout come from the MCU's own clock,
by which the test measures (it drifted from 22101320 to 22112831 cycles a second between runs).

## What the firmware does about it
- Every seconds write is a halt and an immediate restart (`rtc_write_seconds`; `rtc_write` ends with one): the
  halt lasts about 0.3 ms. On a genuine DS1302 the seconds write restarts the second anyway (documented); on the
  user's chip the restart after the halt does it (measured, not documented: the datasheet only says that the
  oscillator stops and starts again). One method, both chips: the firmware does not need to know which it has.
- The nightly correction catches the start of second 30 to about 0.1 ms and writes at the ms (TCOMP builds):
  right to about 1 ms in the simulator, on both kinds of chip.
- What it relies on, then: that a halt of under 1 ms followed by a restart begins a new second, 1 s later. Run this
  test on any other clock (another chip may differ): its first trials use the firmware's own write functions.
- A chip on which even a halt keeps the old beat (`SIM_RTC=gated`) cannot be set to less than a second by any
  firmware. This test says so ("Even a halt does not restart the second").
- "The initial power-on state is not defined" (datasheet) is about the halt bit when the chip first gets power
  (a new battery): `rtc_read` treats a set halt bit as a lost time and the clock starts at its factory time.

## Tested
`make test` runs it in the simulator three times (logs `build/rtc-*.log`): a DS1302 as specified; `SIM_RTC=noreset`,
like the user's chip (writes do not restart the second, a restart after a halt does, at once after up to 1 s,
0.33 s late after 2.5 s); `SIM_RTC=gated`, a halt only pauses the count. The verdicts must be right and the time
moved under 10 ms in all. It also runs the clock firmware's own tests with `SIM_RTC=noreset`
(`build/test-offbrand-*.log`): STC8G (correction to 1 ms) and STC15W (10 ms steps).
Run on the user's clock: see above.
