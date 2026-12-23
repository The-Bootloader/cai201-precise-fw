# Firmware behaviour: settings, alarms and the classic interface

The default interface is now the traditional one, docs/UI.md. The menu below is `make UI=classic`.
The meaning of each setting, the alarms and the reset are the same in both.

Primary source: ICStation manual (`docs/ref/GY19490_manual.pdf`). Where it is silent, the
Banggood manual (`clock.pdf`) is used. **[D]** marks our own decision.

## Reset
Hold SET+UP for 3 s: every segment lights and the buzzer sounds. On release the defaults are
restored and the time becomes 2019-01-01 07:59:50. Ten seconds later, at 8:00, alarm A1 sounds.

## Menu
- Hold SET for 3 s to enter at the year. SET goes to the next step, UP changes the flashing value.
- After 15 s without a key, save and exit.
- Holding UP for 3 s enters at the 24H step (from the Banggood manual).
- **[D]** Holding UP inside the menu repeats. Alarms and hourly reports do not start in the menu.

| Setting | Display | Default |
|---|---|---|
| year 2000-2099 | `2019` | |
| month, day | `1-01` | |
| hour, minute (a change sets seconds to 0) | `7:59` | |
| 24H / 12H | `24H` | 24H |
| hourly report first, last hour | `7-21` | 7-7: off |
| **number of alarms, 1-5** (added at the user's request) | `AL- 1` | 1 |
| for each alarm in use: on/off, hour, minute | `oN:A1` | all off, all 8:00 |
| `oN:E` every day, `--:E` Monday to Friday | `oN: E` | oN |
| automatic brightness | `oN- L` | oN |
| brightness 1-3 (locked while automatic) | `L-3` | 3 |
| temperature calibration -9..9 C, shown as the corrected temperature | `25°C` | 0 |
| C / F | `C` | C |
| colour mode dC-1..4 (RGB display only) | `dC- 3` | 3 |
| alarm melody dU-1..9; UP plays it once | `dU- 1` | 1 |
| time correction -9..9 s per day: first in steps of 0.5, shown rounded to 0.1 (manual: `dE 0`, whole seconds) | ` 0:0d`, `-3:4d` | 0 |
| the same exactly, in steps of 0.01 | `-3:42` | 0 |
| T0 for temperature compensation (not in the manual, STC8G only): off, 15.0..35.0 C; UP goes in steps of 0.5: docs/LIGHT.md | `--  t`, `26:5t` | off |
| daylight saving schedule (not in the manual): off or one of 10: docs/DST.md | `dS:--`, `dS:EU` | off |
| display mode dP-1..4 | `dP- 4` | 4 |

The next SET press saves and exits. The manuals have 3 fixed alarms and 3 melodies, so their
SET press counts no longer apply after the hourly report.

Melodies: 1 Fur Elise, 2 Ode to Joy, 3 Toreador Song, 4 Twinkle Twinkle, 5 Frere Jacques,
6 Westminster chimes, 7 four quick beeps, 8 slow single beep, 9 ding-dong.

Colour modes: 1 = one colour per page, 2 = one colour per digit, 3 = changing, all digits
alike, 4 = changing, each digit different. With 1 or 2 selected, four extra SET steps follow 
the colour mode step to pick the colours (time, temperature, date, week; or digits 1 to 4).

On a clock with the single-colour display the colour mode step is skipped (Banggood: "Single
color without this setting").

Display modes: 1 = time, 2 = time+temperature, 3 = time+date+week, 4 = time+temperature+date+week.

## Where the manuals disagree (ICStation followed)
- `oN:E`: ICStation says daily; Banggood says Monday to Friday.
- The dC numbering differs between the two.

## Our decisions [D]
- At first (and after SET+UP) every alarm and the hourly report are off (the user's choice, 2026-12-23): a reset
  must not wake anyone. Alarm times start at 8:00; the hourly report at 7-7, so that only the last hour needs changing.
- An alarm repeats its tune for 60 s, or until any key is pressed. It replaces the hourly report.
- Switching off the snoozing alarm, or no longer using it (fewer alarms), cancels its snooze (the user's choice,
  2026-12-23). Switching off another alarm does not.
- Hourly report: two short beeps. Equal hours turn it off (Banggood). A range such as 22-6 wraps midnight.
- Pages: time 10 s, others 3 s. Changing colours step every 2 s. Week: Monday = 1, Sunday = 7.
- dU-3 "Spanish bullfighter" plays the Toreador Song from Carmen: the manuals do not name the piece.
- Time correction is applied once a day at 05:00:30, if the clock is powered then. Hundredths are
  made by choosing the moment of the write (10 ms ticks), which restarts the DS1302's current second.
- The correction is measured with `make drift`, not by the clock: docs/SERIAL.md.
- Settings are kept by the RTC battery. With no battery, losing power restores the defaults.
