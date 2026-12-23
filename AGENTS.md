# CAI-201 clock firmware: working notes

Replacement firmware for the CAI-201 4-digit RGB clock kit. C, SDCC, flashed with stcgal.
Update the Status section whenever the state changes.

## Read first
- `docs/HARDWARE.md`: pin maps, display protocol, flashing wiring (from official schematics)
- `docs/UI.md`: the default, traditional interface, and how to add another
- `docs/LIGHT.md`: time and settings sent from `web/clock.html` as flashes of light
- `docs/DST.md`: automatic daylight saving time: schedules, which places are left out and why
- `docs/SERIAL.md`: status report every 10 s on the serial port
- `docs/RTCTEST.md`: test firmware for the clock chip (maybe not a genuine DS1302): does it do what the sub-second timing relies on?
- `docs/AUDIO.md`: (off by default) spoken prompts: how they work, how to change them
- `web/manual.html`: user manual, English and French, prints on A4 and Letter. Describes the default build
  (traditional UI). Update it when the interface, options or web page change.
- `README.md`: the GitHub front page, with images in `docs/img/` (screenshots of the web pages, displays drawn by
  the manual's renderer). Update it when features change.
- `docs/SPEC.md`: settings and the classic interface, plus every decision where the manuals are silent or disagree

## Commands
- `tools/setup.sh`: fetch SDCC 4.5.0, stcgal 1.10 (both into `toolchain/`) and the PDFs. Re-runnable.
- `make`: build `build/stc8g-traditional/cai201.hex`. Options: `MCU=stc15w`, `UI=classic`,
  `VOICE=1` with `SPEAKER=male|female` (replaces the light receiver: both do not fit).
- `make test`: run the built hex in the board simulator (`test/sim.c`), for both MCUs.
- `make diag-flash`, then `make monitor` (9600 baud): bring-up diagnostic, `src/diag.c`. It beeps
  at start, reports pins, supply, ADC and RTC, scans for a two-wire display, then tries the
  shift-register display.
- `make rtc-test-flash`, then `make monitor`: the clock-chip test (docs/RTCTEST.md). `make flash` afterwards.
- `build/sim <mcu> <hex> <seconds> [tm1650|tm1637|ht16k33]`: run any image in the simulator and print its serial output.
- `make monitor` with the normal firmware: status report every 10 s (STC8G with TM1650 display).
- `make drift [HOURS=24] [LOG=drift.csv]`: measure how fast the clock runs, from those reports (`tools/drift.py`).
- `make drift-predict`: table of how precise `make drift` will be after how long. `PC_ERROR=0.010` (s) also works for `drift` and `t0`.
- `make t0 LOGS="warm.csv cool.csv mid.csv"`: the crystal's curve from such logs. Two: T0 and F0, K assumed; three: all.
- `web/t0.html`: the same as `make t0` in the browser, with charts. Its calculation copies `drift.py`'s:
  change both, `test/t0_page_test.py` (in `make test`) compares their text.
- `make flash [PORT=/dev/ttyUSB0] [MCU=...]`: program the clock.

## Layout
- `src/board.h`: registers, pins, brightness and light constants, per MCU
- Hardware: `hal.c` (timers, ADC, buzzer, RGB display), `tm1650.c` (single-colour display), `ds1302.c`
- Clock logic: `settings.c` (stored settings), `clock.c` (alarms, snooze, sensors), `music.c`
- UI building blocks: `keys.c` (input), `draw.c` (output), `fields.c` (edit one setting)
- UI layer: `ui.h` is the interface; `ui_traditional.c` (default) and `ui_classic.c` implement it.
  `make UI=...` links exactly one. Lower layers must not depend on a particular UI.
- `app.c` connects them and handles the SET+UP reset. `main.c`: start-up and loop
- `test/sim.c`: 8051 core plus models of the board's chips, and the tests for both UIs
- `dst.c`: daylight saving time. Its schedules are also in `web/clock.html`, `test/dst_test.py` and docs/DST.md.
- Settings by light: `light.c` (receiver), `remote.c` (applies them), `web/clock.html` (sender).
  After changing the signal or format run `test/light_vectors.sh` (needs Chrome).
  `test/clock_page_test.py` (in `make test`) runs whole sends of the page in both languages.
- `report.c`: status report. `hal_serial_*` in `hal.c` share P3.1 with the UP button: see docs/SERIAL.md.
  The exact meaning of the time in the report is specified there (Timing): `tools/drift.py` depends on it.
- Speech (`VOICE=1` only): `voice.c` (prompts), `celp.c` (decoder). `tools/voice/make_voice.sh`
  generates `voice_prompts.h` and `speech/<speaker>/`; only needed to change prompts.

## Critical facts
- Licence: Apache 2.0 (`LICENSE`). Every source file starts with `SPDX-FileCopyrightText: 2026 The Bootloader` and
  `SPDX-License-Identifier: Apache-2.0` lines; new files too.
  The generators (`make_voice.py`, `light_vectors.sh`) write it. PDFs are third-party: `.gitignore` keeps them out.
- TWO MCU variants share the PCB, with different pin names: STC8G1K17 (default) and
  IAP15W413AS. Read the marking on U1 before flashing.
- TWO display types exist (docs/HARDWARE.md): RGB shift-register and single-colour TM1650.
  The firmware detects which at power-on (`hal_tm1650`).
- Flashing erases the stock firmware for good. STC chips cannot be read back.
- P5.4 drives the display (D0), so `reset_pin_enabled` must be false. `tools/flash.sh` sets it.
- `FOSC` in `src/board.h` must equal the `-t` trim in `tools/flash.sh` (22118.4 kHz).
- STC8G pins start as high-impedance inputs, so port modes must be set at start-up.
- Settings live in the DS1302's 31 bytes of battery RAM, and `settings_t` fills all 31, of which 5 are spare (0).
  If its layout changes, change `SETTINGS_MAGIC` and
  adapt `convert()` in `settings.c`, so that the user keeps the settings.
- The CR1220 (the user's clock has one) is not rechargeable: the DS1302 trickle charger must stay off.
  `rtc_init()` turns it off at every start; `make test` checks that.
- IAP15W413AS has only 256 bytes of XRAM.
- STC8G pins are rated for about 12 MHz by default: keep display pulses well above one CPU cycle.
- `__naked` assembler functions must not use R registers (docs/AUDIO.md, Lessons).
- STC8G direct RAM is full: give new variables `__idata` or `__xdata`
  (also large locals: `NOT_DIRECT` in `clock.c`). ISRs must not use library calls.
- Only write port pins with single-bit operations: interrupts share P1 and P3.
- The user's clock chip does not restart its second when the seconds are written; a halt and restart does
  (docs/RTCTEST.md). Write the seconds only with `rtc_write_seconds` or `rtc_write`, never `write_reg` alone.
- The main loop must never be held up for 20 ms or more (`make test` checks it).

## Testing notes
- `make test` takes about 4.5 minutes (do not run `make clean` meanwhile) and covers both MCUs, both displays, both UIs and the VOICE=1 build. Logs: `build/test-*.log`.
- The simulator jumps over idle loops (`skip()` in `test/sim.c`). `NOSKIP=1 make test` runs every instruction
  instead (about 15 minutes). After changing the simulator's core or chip models, check that both give identical
  logs (last done 2026-12-17: all 9 identical).
- The simulator was written from the same schematics as the firmware, so it cannot reveal an
  error in the schematics or in our reading of them.
- stcgal cannot be tried on a pseudo-terminal: it fails with "Invalid argument" because ptys
  have no parity support. That is not a firmware or option problem.

## Status (2026-12-17)
The user's clock: STC8G1K17 (`MCU=stc8g`, the default), single-colour TM1650 display, adapter on
/dev/ttyUSB0. Flashing works. Its first blank screen was because the firmware only knew the RGB display.
- The firmware detects the TM1650 at power-on, otherwise assumes the RGB display. Runs on the clock.
- The user reported that everything worked after the 9 melodies, 1-5 alarms and new light thresholds.
- The user listened to the speech tests on the clock and chose the smallest codec (docs/AUDIO.md).
- Spoken prompts ran on the clock, but the user found them not intelligible enough: now off by default.
- The clock chip is not a genuine DS1302 (`make rtc-test-flash`, 2026-12-20): writing the seconds does NOT restart
  the second, a restart after a short halt does. Fixed 2026-12-20: every seconds write is a halt and a restart, and
  the correction is timed to 1 ms (docs/RTCTEST.md). The user's third test run confirmed it on the clock. The first correction after setting the time (page, keys) is for
  the whole hours since then, if under 24 (MCU RAM counter, 24 at power-on and after each correction; TCOMP builds). Next: `make flash` (not yet done), set the time from the
  page, then a correction and T0 may be set.
- Defaults changed 2026-12-23 at the user's request: every alarm and the hourly beep off (also on the web page).
  Settings already in the clock stay as they are; only a SET+UP reset or a blank battery RAM takes the new defaults.
- 2026-12-23: switching off the snoozing alarm (or using fewer alarms) cancels its snooze (docs/UI.md).
- NOT yet tried on the clock: settings by light (docs/LIGHT.md), temperature compensation (T0), correction in hundredths in the menu, daylight saving time.
- The automatic time correction was removed on 2026-12-17 at the user's request: the user sets what `make drift` or `make t0` shows.
- Status report and `make drift` work on the clock: first log `drift-bedroom.csv` (2026-12-17). Do not delete it.
- Never tested on hardware: the RGB display and the STC15W build.

Next: `make flash`, then try `web/clock.html` on the real clock. If it is unreliable: try the Slow speed,
then look at the sensor readings in the status report (`make monitor`). Flash free (2026-12-23): 269 bytes;
classic UI 904; VOICE=1 277; STC15W traditional 108, classic 743. docs/SERIAL.md has an idea that saves about 1.7 KB more.
