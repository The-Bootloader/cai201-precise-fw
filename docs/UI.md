# Traditional user interface (default)

`make UI=traditional` (default) or `make UI=classic` (the kit manual's menu, docs/SPEC.md).
"Hold" is 1.5 s, except for the reset.

| Where | Tap SET | Tap UP | Hold SET | Hold UP | Tap both |
|---|---|---|---|---|---|
| Time | date, weekday, temperature, time | show alarm | set clock | set alarm | options |
| Alarm shown | next alarm, or back | alarm on / off | set clock | set this alarm | options |
| Setting something | next value | change (hold repeats) | save and finish | | |
| Ringing | alarm off | snooze 9 minutes | | | |
| Snoozing | cancel the snooze | show alarm | set clock | set alarm | options |

- Peeked screens return to the time after 4 s. Settings save and close after 15 s without a key.
- Alarm shown: its time, or `oFF`. With several alarms, `A1`, `A2` ... appears first.
- Snoozing: switching off the alarm that rang (here, in the options, from the web page, or by lowering the number
  of alarms below it) also cancels its snooze (`clock_tick` in `clock.c`, any UI). Another alarm does not.
- Set clock: hour, minute, year, month, day. Set alarm: hour, minute; this also switches it on.
- While snoozing the colon stops blinking.
- Options, in order: 24H/12H, hourly report first and last hour, number of alarms, alarm days,
  automatic brightness, brightness, temperature calibration, C/F, colours (RGB display only),
  melody, voice on/off (`oN- U`, only with `VOICE=1`), time correction
  in seconds per day (`-3:4d` = -3.4, steps of 0.5), the same in hundredths (`-3:42`), T0 of the temperature compensation (`--  t` = off, `26:5t`), daylight saving schedule (`dS:--` = off, `dS:EU`: DST.md), display mode. Their values are explained in docs/SPEC.md.
- Reset: hold both for 3 s, as in the manual. The default display mode is dP-1, time only.
- An unanswered alarm stops after 60 s.

## Settings from a web page
Open `web/clock.html`: docs/LIGHT.md.

## Spoken prompts
Only with `make VOICE=1`. The clock names the menu and each setting as it is reached, and says "alarm on",
"alarm off", "snooze" and "saved". It never speaks the time or a value. Keys work while it speaks,
and alarms and melodies silence it. Switch it off with the option `oN- U`.

## Adding another interface
Copy `src/ui_traditional.c` to `src/ui_<name>.c`, implement the functions in `src/ui.h`, and
build with `make UI=<name>`. No other file changes. Build one only from these layers:
`keys.h` (input), `draw.h` (output), `fields.h` (edit a setting), `clock.h` (alarm and snooze),
`voice.h` (spoken prompts).
