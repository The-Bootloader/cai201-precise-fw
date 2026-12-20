<!-- SPDX-FileCopyrightText: 2026 The Bootloader -->
<!-- SPDX-License-Identifier: Apache-2.0 -->
# CAI-201 clock firmware

New firmware, written from scratch, for the **CAI-201**: an inexpensive 4-digit LED clock kit with an STC8G1K17
microcontroller and a DS1302 clock chip. It replaces the stock firmware completely. Its aim is a clock that keeps
time to within a second or so a month, and is set from a web page in a few seconds.

<p align="center"><img src="docs/img/display.svg" width="360" alt="The clock showing 10:35"></p>

Not affiliated with the kit's makers.

## What it does

### Precise time
A watch crystal typically gains or loses a few seconds a week, and more when it's warm or cold. The firmware
corrects both, once a night at 5:00, in one step timed to about a millisecond:

- **Crystal calibration.** `make drift` logs the clock's own serial report against the computer's time. It gives
  the drift in seconds per day and ppm, with its uncertainty. You set that correction on the clock in hundredths of a
  second per day (±9 s).
- **Temperature compensation.** A tuning-fork crystal runs slowest away from its turnover temperature T0, along a
  parabola. The clock averages its temperature sensor through the day and corrects for that curve. `make t0` or
  `web/t0.html` finds T0 from two or three logs taken at different temperatures, with error bars and a sanity
  check of the curve.
- **The first night after setting the time** is corrected only for the hours since then.
- **Sub-second setting.** The time is set to the millisecond, including on clock chips that aren't genuine DS1302s
  (docs/RTCTEST.md).
- **Daylight saving time,** optional: 10 schedules covering Europe, North America, Australia, New Zealand, Chile,
  Israel, Egypt and Lebanon (docs/DST.md).

<p align="center"><img src="docs/img/t0-page.png" width="620" alt="The T0 page: result, measured drift of three logs, and the crystal's curve"><br>
<em><code>web/t0.html</code>: the crystal's curve from three logs (here the page's made-up example data).</em></p>

### Set by light from a web page
`web/clock.html` is a single self-contained file that works offline, in English or French. Tick what to send (date and
time to the second, alarms, options, colours), then hold the clock's light sensor against the flashing square. The
clock shows `rEC`, then beeps and shows `donE`. The page times the last flash so that the clock's second begins
exactly on the second it shows.

<p align="center">
<img src="docs/img/clock-page.png" width="380" alt="The setting page: date and time, alarms, options, colours">
<img src="docs/img/sending.png" width="440" alt="The sending screen: the flashing square and a panel with seconds left">
</p>
<p align="center"><em>The setting page, and its sending screen (a still: the square flashes 2 to 10 times a second).</em></p>

### A clock
- Up to 5 alarms (1 by default), every day or Monday to Friday, with a 9-minute snooze. 9 melodies, from public-domain
  tunes to a plain beep. An hourly beep during the hours you choose.
- Automatic brightness from the light sensor; 12 or 24 hours; °C or °F.
- Shows the time, date, weekday and temperature.
- Two button interfaces: a default menu, and a `classic` one close to the stock firmware.
- A **user manual** in English and French that prints on A4 or Letter: `web/manual.html`.

<p align="center"><img src="docs/img/displays.svg" width="620" alt="Display examples: time, date, temperature, correction, T0, receiving"></p>

### Also included, not used by default
- **Spoken prompts** (`make VOICE=1`) for the menus, through the piezo buzzer. A small speech codec (`src/celp.c`)
  plays prompts synthesised with eSpeak NG, in a male or female voice. It works, but isn't intelligible enough on a
  buzzer, so it's off. It replaces settings by light, because both don't fit in flash (docs/AUDIO.md).
- **The kit's 7-colour RGB display** (shift registers) as well as the single-colour TM1650 one. The display is
  detected at power-on. Its colours can be set per page or per digit.
- **The other microcontroller** used on the same board, IAP15W413AS (`MCU=stc15w`). It lacks the status report and
  temperature compensation, for lack of space.
- **A status report** every 10 seconds on the serial port (docs/SERIAL.md), which `make drift` reads.
- **Test firmware:** a bring-up diagnostic (`make diag-flash`), and `make rtc-test-flash`, which checks what the clock
  chip really does when its seconds are written. Some DS1302 clones don't restart the second the way the datasheet
  says (docs/RTCTEST.md).

## Build and flash

### What you need
- A **USB to TTL serial adapter with 5 V logic** (CH340, CP2102, FT232 and the like, set to 5 V if it has a
  jumper): the clock runs at 5 V, and the adapter powers it while flashing.
- A **4-pin 2.54 mm (0.1") pin header**, soldered into the 4 holes marked **P1 / ISP** on the PCB. The kit doesn't
  include it.
- Four female-to-female jumper wires.

### Wiring
The first programming, and every one after it, goes through that connector. The status report (`make monitor`,
`make drift`) uses it too.

| Clock P1 | Adapter |
|---|---|
| GND | GND |
| S2 (TxD) | RXD |
| S1 (RxD) | TXD |
| +5V | 5V (VCC): through a wire you can unplug, to cycle the power |

Unplug the clock's own USB power lead first: never power it from both sides. The adapter powers the clock.

### Steps
On Linux:
```
tools/setup.sh                 # fetches SDCC 4.5.0, stcgal and the reference PDFs into toolchain/ (no root)
make                           # build/stc8g-traditional/cai201.hex
make flash PORT=/dev/ttyUSB0   # then cycle the power when asked
```
`make flash` waits with "Waiting for MCU, please cycle power": disconnect the +5V wire for about a second and
reconnect it. STC chips only accept new firmware in the moment after power-on. If the chip isn't found, it may be
staying powered through the serial lines: unplug TXD too while the power is off. Don't press the clock's buttons
meanwhile: they share these lines. After flashing, the adapter can stay connected to read the status report; if the clock is back on its own USB
lead, unplug the adapter's +5V wire.

Read the marking on the microcontroller (U1) first; for an IAP15W413AS, add `MCU=stc15w`. **Flashing erases the stock
firmware for good**: STC chips can't be read back. More on the pins: docs/HARDWARE.md.

Other options: `UI=classic`, `VOICE=1 SPEAKER=male|female`. Then:
```
make monitor                   # the status report, 9600 baud
make drift HOURS=24            # how fast the clock runs; then set the correction it suggests
make t0 LOGS="a.csv b.csv"     # T0 from logs taken at different temperatures
```

## Tests
`make test` (about 4 minutes) runs every build in a simulator of the board (`test/sim.c`): an 8051 core plus models of
the clock chip (genuine and clone-like), both displays, buttons, buzzer and light sensor. It checks the UIs, alarms,
corrections to the millisecond, settings by light, daylight saving and that the main loop is never held up. It also
tests the web pages in headless Chrome, and `drift.py` against `web/t0.html`.

## Documentation
| | |
|---|---|
| [web/manual.html](web/manual.html) | User manual (English, French) |
| [docs/HARDWARE.md](docs/HARDWARE.md) | Pins, displays, flashing |
| [docs/SPEC.md](docs/SPEC.md) | Settings and interface decisions |
| [docs/LIGHT.md](docs/LIGHT.md) | Settings by light, time correction |
| [docs/SERIAL.md](docs/SERIAL.md) | Status report and its timing |
| [docs/DST.md](docs/DST.md) | Daylight saving schedules |
| [docs/RTCTEST.md](docs/RTCTEST.md) | Clock-chip test |
| [docs/UI.md](docs/UI.md) | The interfaces, adding another |
| [docs/AUDIO.md](docs/AUDIO.md) | Spoken prompts |
| [AGENTS.md](AGENTS.md) | Working notes and status |

## License
Apache License 2.0: see [LICENSE](LICENSE).
