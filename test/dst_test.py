#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 The Bootloader
# SPDX-License-Identifier: Apache-2.0
"""Compares src/dst.c with the time zone database, hour by hour until 2040 (--all: 2099). Part of make test."""
import ctypes
import os
import random
import subprocess
import sys
import tempfile
from datetime import datetime, timedelta, timezone
from zoneinfo import ZoneInfo

HERE = os.path.dirname(os.path.abspath(__file__))
ZONES = ["Europe/London", "Europe/Paris", "Europe/Athens", "America/New_York", "Australia/Sydney", "Pacific/Auckland",
         "America/Santiago", "Asia/Jerusalem", "Africa/Cairo", "Asia/Beirut"]         # schedules 1, 2 ...
HOUR = timedelta(hours=1)
END = 2099 if "--all" in sys.argv else 2040
checks = failures = 0


def ok(cond, what):
    global checks, failures
    checks += 1
    if not cond:
        failures += 1
        if failures < 20:
            print("  FAIL: " + what)


with tempfile.TemporaryDirectory() as tmp:
    lib = os.path.join(tmp, "dst.so")
    # packed, as SDCC lays the settings out
    subprocess.run(["cc", "-shared", "-fPIC", "-O2", "-Wall", "-fpack-struct", "-o", lib, os.path.join(HERE, "dst_host.c")], check=True)
    dst = ctypes.CDLL(lib)


def put(t):
    dst.put(t.year - 2000, t.month, t.day, t.hour, t.minute, t.second, t.isoweekday())


def get():
    y, mo, d, h, m, s = (dst.get(i) for i in range(6))
    return datetime(2000 + y, mo, d, h, m, s)


def local(zone, utc):
    t = utc.replace(tzinfo=timezone.utc).astimezone(zone)
    return t.replace(tzinfo=None), bool(t.dst())


ok(dst.last() == len(ZONES), "a zone for every schedule")
for n, name in enumerate(ZONES, 1):
    zone = ZoneInfo(name)
    utc, end = datetime(2027, 1, 10), datetime(END, 12, 30)
    clock, on = local(zone, utc)
    put(clock); dst.schedule(n, on)
    changes = 0
    while utc < end:                    # the clock runs by itself, checked every full hour
        utc += HOUR
        put(get() + HOUR)
        before = dst.get(6)
        dst.dst_check()
        changes += before != dst.get(6)
        want = local(zone, utc)
        if (get(), bool(dst.get(6))) != want:
            ok(False, "%s: %s, not %s" % (name, get(), want[0]))
            put(want[0]); dst.schedule(n, want[1])
    ok(changes == 2 * (END - 2026), "%s: %d changes" % (name, changes))
    # switched off for up to a year, then checked once
    rnd = random.Random(n)
    for _ in range(1000):
        utc = datetime(2027, 1, 10) + timedelta(minutes=rnd.randrange(60 * 24 * 365 * 70))
        off = timedelta(minutes=rnd.randrange(60 * 24 * 365))
        clock, on = local(zone, utc)
        put(clock + off); dst.schedule(n, on); dst.dst_check()
        ok((get(), bool(dst.get(6))) == local(zone, utc + off), "%s: off from %s for %s: %s" % (name, clock, off, get()))
    # New Year while off
    for t in (datetime(2031, 12, 31, 23, 30), datetime(2032, 1, 1, 0, 30)):
        wall, on = t, bool(t.replace(tzinfo=zone).dst())
        put(t + (HOUR if not on else -HOUR)); dst.schedule(n, not on); dst.dst_check()
        ok(get() == t and dst.get(6) == on, "%s: New Year: %s, not %s" % (name, get(), t))
    # set by hand: the time is right already, only summer or winter has to be found
    t = datetime(2028, 1, 1, 0, 30)
    while t.year < 2029:
        put(t); dst.schedule(n, rnd.randrange(2)); dst.dst_set()
        a = t.replace(tzinfo=zone)
        exists = a.astimezone(timezone.utc).astimezone(zone).replace(tzinfo=None) == t
        ok(get() == t, "setting does not move the time")
        if exists:
            ok(dst.get(6) == bool(a.dst()), "%s: set to %s" % (name, t))
        else:                           # the hour that is skipped: the next check moves on
            dst.dst_check(); ok(get() == t + HOUR and dst.get(6) == 1, "%s: %s does not exist" % (name, t))
        t += HOUR
put(datetime(2027, 7, 1, 12)); dst.schedule(0, 1); dst.dst_set(); dst.dst_check()
ok(dst.get(6) == 0 and get() == datetime(2027, 7, 1, 12), "off")
print("dst.c: %d checks, %d failures" % (checks, failures))
sys.exit(failures != 0)
