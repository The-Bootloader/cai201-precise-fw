# Status report on the serial port

The clock firmware writes a report about 1 s after start and then every 10 s: 9600 baud, 8N1.
`make monitor` shows it (Ctrl+] ends it). Wiring as for flashing (HARDWARE.md). Code: `src/report.c`.

Only in the STC8G build without the voice (`REPORT` in the Makefile: no room elsewhere), and only with
the TM1650 display: the RGB display needs timer 2, which makes the baud rate.

- The output shares its pin (P3.1) with the UP button. Characters are sent only between two reads of
  the buttons, and pause while UP is pressed; a character under way at that moment is lost.
- P3.0, the input, is the SET button: anything typed in the monitor can act as SET presses. Do not type.

| Line | Contents |
|---|---|
| time | clock time when the report started, see Timing; `up`: time since start (h:mm:ss) |
| corr | nightly correction as set (s per day), `T0`: only with temperature compensation, and what it adds at the temperatures since the last correction; `done`: sum of the nightly corrections since the clock started |
| adc | readings now and average (0-1023; light: 0 = bright), corrected temperature, automatic brightness level (1-3), supply voltage (from the chip's 1.19 V reference) |
| rx | light receiver (LIGHT.md): brightest-darkest reading since the last report (`off`: alarm ringing or menu open), unit length while a preamble or message comes in, messages received and failed since start |
| alarm | days, alarms in use, melody, `ring` or `snooze` while active |
| opt | 12/24 h, pages (dP), `bn` brightness, hourly chime, temperature offset, colour mode (dC), daylight saving schedule (DST.md; `on`: summer time now) |

## Timing

The exact meaning of the time in a report. `report.c` and `tools/drift.py` both follow it; changes need both.

1. A report starts with the **mark**: the first character (CR) after at least 2 s of silence.
2. The time in the `time` line, to 1 ms, is the clock's time **when the start bit of the mark began**.
   The firmware sends the mark first, notes the time, and only then makes the text. So a late mark (UP
   pressed, firmware busy) has a later time, and how long the text takes does not matter.
3. The firmware notices a new second of the DS1302 at its next 10 ms tick. The time is therefore 0 to
   10.5 ms behind the DS1302, depending on how the two happen to line up; `drift.py` adds the average, 5 ms.
   `make test` checks these limits, with UP held and an alarm ringing too.
4. The computer times only the arrival of the mark, and subtracts its length: 10 bits at 9600 baud, 1.04 ms.
5. What is left: the serial adapter and the operating system pass the mark on after a delay. A constant
   delay does not affect the drift, only `clock ahead`. The variation is usually 1 ms with the adapter in
   low latency mode (which `drift.py` asks for), and up to 16 ms without; it averages out.
6. A report that does not start with the mark, or has no 3-digit fraction, is not used.

## Measuring the drift: make drift

The clock does not measure its own drift: this is how to find the correction to set.

`make drift [HOURS=24] [LOG=drift.csv]` (`tools/drift.py`) compares the time in the reports with this
computer's time and shows how fast or slow the clock runs, more precisely with every report. Ctrl+C ends
it and shows the best correction. It only listens. Not together with `make monitor` or `make flash`.

- `drift`: without the nightly correction; + = fast. The range (95%) covers the scatter of the reports and
  an error of this computer's time (10 ms assumed, `--pc-error`). That must be synchronized (`timedatectl`).
- `best`: the correction to set in the clock's options menu or on the web page (docs/UI.md, LIGHT.md), as measured so far. `?`: may still change (range over
  0.025 s per day). In brackets: the correction in use. `ppm`: 1 s per day = 11.57 ppm.
- Nightly corrections are taken out exactly, from `done`: a small one is too small to see as a jump. When the clock is set, the same measurement goes on.
- Temperature: from the sensor's average reading, to about 0.1 C, without the clock's temperature setting.
- Log columns: computer time, clock time, correction, done, up (s), adc, temperature (C), T0 set on the clock.
- With `LOG`, the same command later goes on with the measurement in that file.
- With T0 set on the clock, `best` is the correction at T0 and leaves out what the clock adds by itself.
- `make t0 LOGS="warm.csv cool.csv [third.csv ...]"` calculates the crystal's curve from logs at different
  average temperatures (a whole day each, 5 C or more apart): drift = F0 - K x (T - T0)^2, plus K x the variance of
  T within a log. Three unknowns: T0, the drift F0 there, and K.
  - Two logs give T0 and F0 only. K is assumed: 0.034 ppm/C^2 +/- 15%, the usual value in datasheets (some: 0.036-0.04).
  - Three or more logs give all three (exact with three, least squares with more). If K comes out less certain
    than 15%, the assumed one is used, and it says so.
  - Sanity check, with three or more logs: beta = -K = (f1 - f2) / (f0 ((T1 - T0)^2 - (T2 - T0)^2)) should be -0.03 to
    -0.04 ppm/C^2. More than 0.005 outside, and not explained by the error range: a warning not to use the values.
    Usual reasons: the crystal was not as warm as the sensor because the temperature was changing (thermal lag), or a log
    is too short. So start a log about an hour after moving the clock. Not possible with two logs: there T0 comes
    from an assumed beta, and the formula would only return that.
  - The clock's firmware always uses K = 0.034. The values "to set" are the T0 and correction that fit the logs
    best with that K, so they can differ a little from the measured T0 and F0; it shows what that leaves.
  - That T0 is in half degrees, as in the clock's menu; the correction allows for the rounding.
  - Then a table: the drift expected if the average temperature stays at 10 to 35 C, with nothing set, with only T0
    (correction 0), with only the correction (T0 off), and with both, as "to set"; and the correction that would suit
    each temperature without T0.
  - "How sure": the drift with both set if the crystal is at an edge of what the logs allow (95 %): F0, T0 or K at
    either end of its range (F0: the logs' combined error; for an edge of T0, F0 is fitted again; for an edge of K, T0
    and F0 are). The last column is the worst of them, in s per month. It grows away from the logs' temperatures.
  - `web/t0.html` does the same in the browser, with charts: open it, choose the logs. It shows the same text, and
    `test/t0_page_test.py` (part of `make test`, needs Chrome) checks that it is identical to `make t0`'s.
    Error bars: the drift of each log (95 %), dashed lines for it in the measurements, and shaded bands spanning
    the edge crystals around the curve and around the drift with nothing set and with both set. Its
    calculation is a copy of `drift.py`'s: change both. "Try with made-up logs" shows it with simulated data.
  - Temperatures are as this sensor reads them: T0 and K include its errors, which is what the clock needs.
- `make drift-predict [PC_ERROR=0.010]` shows a table of how precise the result will be after how long, without the
  clock. It uses the formula of `make drift` itself, with a report every 10 s and 3 ms scatter (as in the first real
  log). The computer's time dominates, so the uncertainty halves when the time doubles: about 0.48 s per day (5.6 ppm)
  divided by the hours. Temperature changes are not included.
- `PC_ERROR` (s), also for `make drift` and `make t0`: how far this computer's time may be off. Lower it only if
  you know that it is better (`chronyc tracking`, or `timedatectl timesync-status`).
- Run it for a whole day or more: the crystal follows the room temperature.
- Method: one line fitted to (clock - computer), with a new starting point after each jump over 50 ms.
  A single late report is ignored. Tests: `test/drift_test.py`, part of `make test`.

## Possible improvement: decode on the computer

Most of the report's size is code that formats text, not the strings. A prototype that sent one line of
raw hex instead took 635 bytes in all, when the text report took 2,857. Not done: the user chose to keep
the text for now (2026-12-16). To do it when flash runs short: every 10 s send `#`, a version byte, the
DS1302 registers and battery RAM (they hold the time and all settings) and the internal values (phase,
ADC readings, light range, counters, uptime) as hex; `make monitor` then runs a script that prints the report.
