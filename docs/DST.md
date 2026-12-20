# Daylight saving time

The clock can move itself by an hour on the dates of a schedule, chosen in the options menu (`dS:EU`) or on
the web page. Default: off. Code: `src/dst.c`. In all builds except `VOICE=1` (no room).

| | Menu | For | Summer time starts | ends |
|---|---|---|---|---|
| 0 | `dS:--` | off | | |
| 1 | `dS:Gb` | UK, Ireland, Portugal, Canary Islands | last Sunday in March, 1:00 | last Sunday in October, 2:00 |
| 2 | `dS:EU` | Central Europe: Spain and France to Poland and Serbia | the same, 2:00 | the same, 3:00 |
| 3 | `dS:EE` | Eastern Europe: Finland, the Baltics, Ukraine, Moldova, Romania, Bulgaria, Greece, Cyprus | the same, 3:00 | the same, 4:00 |
| 4 | `dS:US` | USA, eastern Canada, Mexico's US border, Bermuda, Bahamas, Haiti | second Sunday in March, 2:00 | first Sunday in November, 2:00 |
| 5 | `dS:AU` | Australia: NSW, Victoria, Tasmania, ACT, South Australia; Norfolk Island | first Sunday in October, 2:00 | first Sunday in April, 3:00 |
| 6 | `dS:nZ` | New Zealand | last Sunday in September, 2:00 | first Sunday in April, 3:00 |
| 7 | `dS:CL` | Chile, except Easter Island, Aysen and Magallanes | first Sunday from 2 September, 0:00 | first Sunday from 2 April, 0:00 |
| 8 | `dS:IL` | Israel | Friday before the last Sunday in March, 2:00 | last Sunday in October, 2:00 |
| 9 | `dS:EG` | Egypt | last Friday in April, 0:00 | last Thursday in October, 24:00 |
| 10 | `dS:Lb` | Lebanon | last Sunday in March, 0:00 | last Sunday in October, 0:00 |

Hours are the clock's just before the change. The display shows S like 5, Z like 2 and I like 1.

## Why these
**Verified 2026-12-17.** Every time zone in the IANA database, version 2026f, grouped by its changes from 2028 to 2037. Left out:
- Not a fixed rule: Palestine (follows Ramadan). Morocco had the same problem, and dropped it in 2026.
- Uncertain: Cuba stays on summer time until November 2027. Its rule after that: the US dates, at 0:00.
- Small, with changes at other hours: Azores, Greenland, Easter Island. Not a whole hour: Lord Howe Island.
  Chatham Islands: at 2:45. Troll station in Antarctica: 2 hours.
- Places that dropped it need `off`, among them most of Mexico, Brazil, Paraguay, Turkey, Russia, Iran, Jordan,
  Syria, and in 2026 British Columbia, Alberta, Manitoba and the Northwest Territories.

Governments change these rules. A new one is a line in `dst_rules` (8 bytes), in `rules` on the page, in
`ZONES` of `test/dst_test.py` and here; 5 more fit in the 4 bits of the setting.
The page shows each rule, example countries and the date of verification. After checking the rules again
(<https://www.iana.org/time-zones>, file NEWS), change that date on the page and here.

## How it works
- Storage: 4 bits for the schedule and 1 bit, `dst_on`, for whether the clock is on summer time now. Without
  that bit the hour that comes twice in autumn could not be told apart.
- `dst_check`, at every full minute and at start: is it summer time by the date and hour? If `dst_on` differs, the hour
  (and if needed the date) changes. So a change that fell in a time without power is made at start. The
  seconds run on undisturbed: the accuracy does not suffer.
- `dst_set`, after the time, date or schedule is set: the time counts as right, only `dst_on` is found out. So
  set the time as it is now, and choosing a schedule never moves the clock. During the repeated hour the first pass is
  assumed: set in the second one, the clock goes back once more.
- It waits while a setting is being changed.
- An alarm in the skipped hour does not ring that day; in the repeated hour it rings twice.
- The daily time correction is at 05:00:30, an hour that no schedule skips or repeats (it was 03:00:30).
- `make drift` notes the change as `time changed by +3600.00 s` and goes on measuring.

## Tested
- `test/dst_test.py` (part of `make test`): `src/dst.c` itself, hour by hour, against the computer's time zone database
  until 2040 (`--all`: 2099), also after up to a year without power and for every hour that can be set.
- Simulator: changes to the second, alarms, menu, page, settings kept.
- NOT yet tried on the real clock.
