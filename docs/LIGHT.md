# Settings by light

`web/clock.html` is one self-contained page (no network needed), in English or French: the browser's preferred
language, English if it is neither (also `web/manual.html`). Buttons at the top switch it; `#fr` or `#en` in the address overrides it. Its texts are in `FR` and `RULES`: a new
text needs its French there. It sends the time and settings as
a blinking square; the clock receives them with its light sensor. One way only: the page cannot
read the clock, so each section (time, alarms, options, colours) is sent only if ticked.

The clock listens all the time, except while ringing, while a setting is being changed or a button is
held. It shows `rEC` while receiving, then beeps and shows `donE`, or shows `Err` silently. The page
repeats the message until stopped.

## Signal
The sensor (GL5516, about 30 ms, slower in the dark) is the limit. So the data is in the time from
one dark-to-bright edge to the next: the sensor's delay is nearly equal for all edges and cancels.

| | Interval in units U |
|---|---|
| Preamble | 3, eight times (the clock needs 4) |
| Start | 8 |
| Two bits, most significant first | 2, 3, 4 or 5 |

- Each flash lasts 1 U. One more flash ends the last interval.
- The clock measures U from the preamble: 30 to 200 ms. The page offers 50, 67 and 100 ms,
  rounded to whole screen refreshes.
- Duration at 67 ms: time about 10 s, time + 1 alarm + options about 17 s.
- A reading counts as a change when it moves by 1/32 of itself plus 7 (of 1023).
- Automatic brightness pauses during the flashes.

## Message
Length of the whole message without CRC (low 5 bits) | 0x80, then section flags (1 time, 2 alarms,
4 options, 8 colours), the sections in that order, CRC-16/CCITT (start 0xFFFF, high byte first).

| Section | Bytes |
|---|---|
| Time | year - 2000, month, day, hour, minute, second. Valid at the start of the last flash |

The page shows the time with seconds, and the sending screen the time that the message sets. A time entered by hand
(with seconds) runs on from the moment it is entered. `test/clock_page_test.py` checks that the last flash begins on
the second shown (within a few ms) for both.
| Alarms | count, +128 = every day; then for each: hour, +32 = on; minute |
| Options | bit 0 24-hour, 1 automatic brightness, 2 Fahrenheit, 3-4 brightness 1-3, 5-6 display mode - 1, 7 zero; report from + 32 x (DST schedule >> 2), report to + 32 x (schedule & 3) (docs/DST.md); temperature correction + 9; time correction in 0.01 s per day + 900: high 3 bits + 16 x melody 0-8, then low 8 bits; T0: 0 = off, 1 = 15.0 C .. 201 = 35.0 C |
| Colours | mode 1-4; 4 bytes: page colour + 16 x digit colour |

The clock checks every value and applies all or nothing. To change the format, edit
`<script id="core">` in the page and `src/remote.c`, run `test/light_vectors.sh`, then `make test`.

## Time correction
A fixed correction, -9.00 to +9.00 s per day, added every night at 05:00:30 (`correct_time` in `src/clock.c`),
to about 1 ms (10 ms steps in builds without TCOMP). It writes the seconds with a halt and a restart, which works
on the user's chip too (docs/RTCTEST.md).
- Measure it with `make drift` (docs/SERIAL.md) and set it here or in the clock's options menu. With T0: `make t0`.
- Setting the time, from here or with the buttons, does not change it. But the first correction after it is only for
  the whole hours since then, if under 24 (it drifted only since then): counted in the MCU's RAM, from 24 at
  power-on, 0 when the time is set, back to 24 after each correction (TCOMP builds; the others always correct a day).
- The firmware used to measure the drift itself from the times sent by the page. Removed on 2026-12-17 to save
  flash (1.5 KB): `make drift` is far more precise.

## Temperature compensation
`compensate` in `src/clock.c`; only in the STC8G build without the voice (`TCOMP` in the Makefile: no room elsewhere).
- A watch crystal runs fastest at T0, typically 25 C +/- 5, and slower by 0.034 ppm x (T - T0)^2 away from it.
  With T0 set (menu, web page), the nightly correction adds 0.00294 s x the average of (T - T0)^2 since the last one.
- T is the sensor's reading, sampled every minute, **without** the user's temperature calibration: the same as in
  `make drift` logs, from which `make t0` calculates T0.
- With T0 set, the time correction is the one at T0: set both values that `make t0` shows.
- A night without power has no correction at all. Temperatures while running on the battery are not known.

## Code
`src/light.c` (edges, bits, CRC), `src/remote.c` (applies the sections), `app.c` (messages on the
display). About 2 KB of flash. Left out when `VOICE=1`, as both do not fit.

## Tested
- Simulator: messages made by the page's own code, with sensor delays up to 60 ms (brighter) and
  200 ms (darker), late screen frames, dim and bright screens and room light on the sensor.
  Damaged messages and random light change nothing.
- Chrome: the real flashes decode correctly and end within a few ms of the announced second.
- NOT yet tried with the real clock and sensor.
