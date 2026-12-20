#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 The Bootloader
# SPDX-License-Identifier: Apache-2.0
"""Measures how fast or slow the clock runs, from its status report (docs/SERIAL.md) and this
computer's time. The longer it runs, the more precise the result. Only listens, never sends."""
import argparse
import csv
import math
import os
import re
import subprocess
import sys
import time
from datetime import datetime, timezone

DAY = 86400.0
PPM = 1e6 / DAY         # 1 s per day = 11.57 ppm
CURVE = 0.034 / PPM     # s per day per C^2: how much a watch crystal slows away from its best temperature
CURVE_ERROR = 0.15      # this differs by about 15 % between crystals
BETA = (0.030, 0.040)   # -beta in ppm/C^2: what a tuning fork crystal should have ...
BETA_FAR = 0.005        # ... and how much more or less than that means a wrong measurement
# Timing convention, docs/SERIAL.md: the time in a report is the clock's when the first character began
MARK = 10 / 9600.0      # s: the computer sees that character only when it is complete
NOTICE = 0.005          # s: the clock notices a new second 0 to 10 ms late
JUMP = 0.05             # s: more than the scatter of one report
PERIOD = 10.0           # s between reports
SCATTER = 0.003         # s: of one report. The clock sees its seconds 0 to 0.01 s late. As measured on the clock.
SETTLED = 0.025         # s per day: precise enough for the correction to be shown without "?"
STEP = 0.01             # s per day: step of the correction on the clock
TIME = re.compile(r"^\r\ntime (20\d\d-\d\d-\d\d) \w+ (\d\d:\d\d:\d\d)\.(\d\d\d), ")
OLD = re.compile(r"time\s+20\d\d-\d\d-\d\d \w+ \d\d:\d\d:\d\d\.\d\d, ")
CORR = re.compile(r"corr ([+-]\d+\.\d+)")
DONE = re.compile(r"done ([+-]\d+\.\d\d) s")         # all nightly corrections since the clock started
UP = re.compile(r", up (\d+):(\d\d):(\d\d)")
SET_T0 = re.compile(r", T0 (\d+\.\d) C ")              # only while the clock compensates
TEMP = re.compile(r"adc temp \d+ avg (\d+) ")
FIELDS = ["computer", "clock", "correction", "done", "up", "adc", "temperature", "t0"]


class Section:
    """Running sums over (computer time, difference), relative to the first report"""

    def __init__(self):
        self.n = 0
        self.origin = None
        self.recent = []
        self.t = self.d = self.tt = self.td = self.dd = 0.0
        self.step_tt = self.step_td = self.step_dd = 0.0

    def add(self, pc, diff):
        if not self.n:
            self.origin = (pc, diff)
        else:
            dt, dd = pc - self.recent[-1][0], diff - self.recent[-1][1]
            self.step_tt += dt * dt
            self.step_td += dt * dd
            self.step_dd += dd * dd
        t, d = pc - self.origin[0], diff - self.origin[1]
        self.n += 1
        self.t += t
        self.d += d
        self.tt += t * t
        self.td += t * d
        self.dd += d * d
        self.recent = self.recent[-4:] + [(pc, diff)]


def uncertainty(noise, sxx, alike, span, pc_error):
    """95 % range of the drift in s per day. noise: variance of one report, sxx: sum of the squared distances
    in time from their average, alike: how much neighbouring errors resemble each other (0 to 1)"""
    scatter = 2 * math.sqrt(noise / sxx * (1 + alike) / (1 - alike))
    return math.hypot(scatter, 2 * pc_error / span) * DAY


class Drift:
    """Fits one rate to the difference between the clock and the computer. When the time jumps
    (clock set, computer's clock set), a new section starts: same rate, new starting point."""

    def __init__(self, pc_error=0.010):
        self.pc_error = pc_error
        self.sections = [Section()]
        self.shift = 0.0                # nightly corrections taken out so far
        self.last_done = self.began = None      # began: computer time when the clock started
        self.pending = None
        self.dropped = 0
        self.rate = self.error = None   # s per day; 95 %
        self.span = 0.0

    def add(self, pc, clock, corr=0.0, done=None, up=None):
        """Returns "" or what was special about this report. Firmware that does not report the
        corrections done: they are recognized by their time and size."""
        diff = clock - pc
        note = ""
        if done is not None:
            # its running time is counted less exactly than its clock: allow 1 %
            if self.began is not None and up is not None and \
                    pc - up > self.began + 60 + 0.01 * (pc - self.last_pc):
                self.last_done = 0.0            # the clock has restarted and counts again
                note = "clock restarted"
            step = done - self.last_done if self.last_done is not None else 0.0
            self.last_done, self.last_pc = done, pc
            self.began = pc - up if up is not None else None
            if abs(step) > 0.001:
                self.shift += step
                note = "nightly correction %+.2f s" % step
        section = self.sections[-1]
        if not section.n:
            section.add(pc, diff - self.shift)
            return note
        jump = diff - self.shift - self._expected(pc)
        # after a pause of the measurement the drift itself is less certain
        limit = JUMP + (pc - section.recent[-1][0]) / DAY * (min(self.error, 10) if self.error else 10)
        if abs(jump) > limit:
            if self.pending is None or abs(self.pending - jump) > limit:
                if self.pending is not None:
                    self.dropped += 1
                self.pending = jump     # a late report, or a real jump? The next one tells.
                return note
            second = round(clock) % 86400
            if done is None and corr and abs(jump - corr) < JUMP and 3 * 3600 + 30 <= second < 3 * 3600 + 90:
                self.shift += corr      # exactly known: the section goes on
                note = "nightly correction %+.2f s" % corr
            else:
                section = Section()
                self.sections.append(section)
                note = "time changed by %+.2f s" % jump
        elif self.pending is not None:
            self.dropped += 1
        self.pending = None
        section.add(pc, diff - self.shift)
        self._fit()
        return note

    def _expected(self, pc):
        last = self.sections[-1].recent
        recent = sorted(d for _, d in last)
        t = last[len(last) // 2][0]
        rate = self.rate if self.rate is not None and self.error < 10 else 0.0
        return recent[len(recent) // 2] + rate * (pc - t) / DAY

    def _fit(self):
        sxx = sxy = syy = squares = steps = 0.0
        n = parts = 0
        for s in self.sections:
            if s.n < 2:
                continue
            sxx += s.tt - s.t * s.t / s.n
            sxy += s.td - s.t * s.d / s.n
            syy += s.dd - s.d * s.d / s.n
            squares += (s.recent[-1][0] - s.origin[0]) ** 2
            n += s.n
            parts += 1
        self.span = math.sqrt(squares)
        free = n - parts - 1
        if free < 3 or not sxx:
            return
        rate = sxy / sxx
        total = max(syy - rate * sxy, 1e-9)             # sum of the squared errors
        for s in self.sections:                         # the same for the steps between neighbours
            steps += s.step_dd - 2 * rate * s.step_td + rate * rate * s.step_tt
        # neighbouring errors are often alike, so they count for less than their number suggests
        alike = min(max(1 - steps / (2 * total), 0.0), 0.99)
        self.rate = rate * DAY
        self.error = uncertainty(max(total / free, SCATTER ** 2), sxx, alike, self.span, self.pc_error)


def degrees(adc):
    """Temperature in C from the sensor reading: 10K divider, 10K thermistor with B = 3950. Not
    corrected with the clock's temperature setting, so that the values in a log stay comparable."""
    if not 0 < adc < 1023:
        return None
    return 1 / (1 / 298.15 + math.log(adc / (1023 - adc)) / 3950) - 273.15


def parse(text):
    """Returns what FIELDS names, without "computer", or None. Time: the clock's at the mark, in s as
    if UTC. Fields that the firmware does not send are None."""
    t = TIME.search(text)
    if not t:
        return None
    try:
        when = datetime.strptime(t[1] + " " + t[2], "%Y-%m-%d %H:%M:%S").replace(tzinfo=timezone.utc)
    except ValueError:
        return None
    c, d, u, a = CORR.search(text), DONE.search(text), UP.search(text), TEMP.search(text)
    t0 = SET_T0.search(text)
    return {"clock": when.timestamp() + int(t[3]) / 1000 + NOTICE,
            "correction": float(c[1]) if c else None,
            "done": float(d[1]) if d else None,
            "up": int(u[1]) * 3600 + int(u[2]) * 60 + int(u[3]) if u else None,
            "adc": int(a[1]) if a else None,
            "temperature": degrees(int(a[1])) if a else None,
            "t0": float(t0[1]) if t0 else None}


class Temperature:
    """Average, lowest and highest"""

    def __init__(self):
        self.n, self.sum, self.squares, self.low, self.high = 0, 0.0, 0.0, 1e9, -1e9

    def add(self, t):
        if t is not None:
            self.n += 1
            self.sum += t
            self.squares += t * t
            self.low, self.high = min(self.low, t), max(self.high, t)


def reports(port):
    """Yields (computer time when the mark began, text) for every complete report. Only the arrival of
    the first character is timed: the rest may take as long as it likes."""
    import serial
    try:
        link = serial.Serial(port, 9600, timeout=0.5)
    except serial.SerialException as e:
        sys.exit("Cannot open %s: %s" % (port, e))
    try:
        link.set_low_latency_mode(True)         # else some adapters hold data for 16 ms
    except Exception:
        pass
    link.reset_input_buffer()
    text, start, last = b"", None, time.monotonic()
    while True:
        try:
            data = link.read(1)
            now, mono = time.time() - MARK, time.monotonic()
            data += link.read(link.in_waiting)
        except (serial.SerialException, OSError) as e:
            print("\nLost the serial port: %s" % e)
            return
        if data:
            if mono - last > 2:                 # silence before it: the start of a report
                text, start = b"", now
            text += data
            last = mono
        elif start and mono - last > 1:
            yield start, text.decode("ascii", "replace")
            start = None
        elif mono - last > 25:
            last = mono - 3
            yield None, ""


def span_text(s):
    s = int(s)
    return "%d d %02d:%02d" % (s // 86400, s // 3600 % 24, s // 60 % 60) if s >= 86400 \
        else "%d:%02d:%02d" % (s // 3600, s // 60 % 60, s % 60)


HEADER = ("  measured     drift in s per day          in ppm        s/month   correction: best (now)"
          "   clock ahead  temp")


def compensation(temps, t0):
    """s per day that a clock with T0 set adds by itself, at the temperatures so far"""
    if t0 is None or not temps.n:
        return 0.0
    return CURVE * (temps.squares / temps.n - 2 * t0 * temps.sum / temps.n + t0 * t0)


def best_correction(d, temps, t0):
    """What to set on the clock or the web page: steps of 0.01 s per day, 9 at most"""
    return max(-9.0, min(9.0, round(-d.rate - compensation(temps, t0), 2))) + 0.0


def row(d, clock, pc, corr, temp, temps, t0):
    ahead = clock - pc - datetime.fromtimestamp(pc).astimezone().utcoffset().total_seconds()
    ahead = "%+.2f s" % ahead if abs(ahead) < 1000 else "> 999 s"
    temp = "%+.1f C" % temp if temp is not None else ""
    now = "(%+.2f)" % corr if corr is not None else ""
    if d.rate is None or d.error > 50:
        return "%10s   %-52s %-6s %7s %13s  %s" % (span_text(d.span), "measuring ...", "", now, ahead, temp)
    k = 3 if d.error < 0.02 else 2 if d.error < 1 else 1
    best = "%+.2f" % best_correction(d, temps, t0) + ("" if d.error <= SETTLED else "?")    # ? = may still change
    return "%10s   %+8.*f +/- %-6.*f %+8.*f +/- %-6.*f %+8.1f       %-6s %7s %13s  %s" % (
        span_text(d.span), k, d.rate, k, d.error, k - 1, d.rate * PPM, k - 1, d.error * PPM,
        d.rate * 30, best, now, ahead, temp)


def summary(d, corr, temp, t0):
    if d.rate is None or d.error > 9:
        print("Too short for a result: about 10 minutes give a first idea, a day a good one.")
        return
    best, comp = best_correction(d, temp, t0), compensation(temp, t0)
    print("Measured for %s. Without correction the clock runs %.3f s per day too %s (+/- %.3f)\n"
          "= %.2f ppm (+/- %.2f)." % (span_text(d.span), abs(d.rate), "fast" if d.rate > 0 else "slow",
                                     d.error, abs(d.rate) * PPM, d.error * PPM))
    if t0 is not None:
        print("T0 is set to %.1f C: the clock adds %+.2f s per day at these temperatures." % (t0, comp))
    if corr is not None:
        print("Correction now:  %+.2f s per day, leaves %+6.1f s per month" % (corr, (d.rate + comp + corr) * 30))
    print("Best correction: %+.2f s per day, leaves %+6.1f s per month (+/- %.1f)" % (
        best, (d.rate + comp + best) * 30, d.error * 30))
    if temp.n:
        print("Temperature at the sensor: %.1f C on average, %.1f to %.1f" % (temp.sum / temp.n, temp.low, temp.high))
    if d.error > SETTLED:
        print("Not yet precise enough for the last digit: let it run longer.")
    if d.span < 0.9 * DAY:
        print("Less than a day: the daily temperature cycle is not averaged out yet.")
    if d.dropped:
        print("%d late reports were ignored." % d.dropped)


def load(name, d, temps):
    """Feeds a log to d and temps. Returns its columns, the last correction, the number of reports."""
    corr, seen = None, 0
    with open(name, newline="") as f:
        rows = csv.DictReader(f)
        if not {"computer", "clock", "correction"} <= set(rows.fieldnames or []):
            sys.exit("%s is not a log of this script" % name)
        for r in rows:
            try:
                pc, clock = float(r["computer"]), float(r["clock"])
                corr = float(r["correction"]) if r["correction"] else None
                done, up, adc = (float(r[k]) if r.get(k) else None for k in ("done", "up", "adc"))
            except (TypeError, ValueError):
                continue                # a line cut off when the last run ended
            d.add(pc, clock, corr or 0.0, done, up)
            temps.add(degrees(adc) if adc else None)    # older logs: whole degrees only, not used
            seen += 1
    return rows.fieldnames, corr, seen


def turnover(points, curve=CURVE):
    """points: (temperature, its variance, drift, uncertainty of the drift), one per log.
    drift = best - curve * (temperature - T0)^2 is a straight line once curve * temperature^2 is
    added. Returns T0, its uncertainty, and the drift at T0."""
    w = [1 / e ** 2 for _, _, _, e in points]
    y = [g + curve * (t * t + v) for t, v, g, _ in points]
    total = sum(w)
    mt = sum(a * p[0] for a, p in zip(w, points)) / total
    my = sum(a * b for a, b in zip(w, y)) / total
    spread = sum(a * (p[0] - mt) ** 2 for a, p in zip(w, points))
    slope = sum(a * (p[0] - mt) * (b - my) for a, p, b in zip(w, points, y)) / spread
    t0 = slope / (2 * curve)
    return t0, 1 / math.sqrt(spread) / (2 * curve), my - slope * mt + curve * t0 * t0


def full_curve(points):
    """The same from three or more logs, but the curve is measured too: least squares for
    drift = a + b x + c (x^2 + variance), x = temperature - their average. With three logs that is the
    exact solution. Returns ((T0, error), (drift at T0, error), (curve, error)), or None if the
    temperatures do not give a curve."""
    m = sum(p[0] for p in points) / len(points)
    rows = [((1.0, t - m, (t - m) ** 2 + v), g, 1 / e ** 2) for t, v, g, e in points]
    n = [[sum(w * x[i] * x[j] for x, _, w in rows) for j in range(3)] for i in range(3)]
    y = [sum(w * x[i] * g for x, g, w in rows) for i in range(3)]

    def minor(i, j):
        (p, q), (r, s) = [[n[k][l] for l in range(3) if l != j] for k in range(3) if k != i]
        return (p * s - q * r) * (-1) ** (i + j)

    det = sum(n[0][j] * minor(0, j) for j in range(3))
    if det <= 1e-9 * n[0][0] * n[1][1] * n[2][2]:
        return None
    cov = [[minor(i, j) / det for j in range(3)] for i in range(3)]         # the inverse of n
    a, b, c = (sum(cov[i][j] * y[j] for j in range(3)) for i in range(3))
    if c >= 0:
        return None

    def error(*k):
        return math.sqrt(max(sum(k[i] * k[j] * cov[i][j] for i in range(3) for j in range(3)), 0.0))

    h = b / (2 * c)
    return (m - h, error(0, -1 / (2 * c), h / c)), (a - h * b / 2, error(1, -h, h * h)), (-c, error(0, 0, 1))


def check_beta(k, error):
    """Sanity check of a measured curve, in ppm/C^2. Returns (whether to believe it, what to say).
    beta = (f1 - f2) / (f0 ((T1 - T0)^2 - (T2 - T0)^2)) is -k: the fit uses all logs at once for it, and
    adds the variance of the temperature within each."""
    low, high = BETA
    text = "Sanity check: beta = %.4f ppm/C^2 (+/- %.4f), expected %.2f to %.2f: " % (-k, error, -low, -high)
    if low <= k <= high:
        return True, text + "good."
    if k + error >= low and k - error <= high:
        return True, text + "outside,\nbut the logs are too short or too alike in temperature to tell. Use longer ones."
    if low - BETA_FAR <= k <= high + BETA_FAR:
        return True, text + "slightly outside,\nstill possible. If you can, repeat the log you trust least."
    return False, "WARNING: " + text + (
        "far outside.\nOne of the logs is probably wrong: the temperature changed while it ran, so that the crystal was not\n"
        "as warm as the sensor (thermal lag), a log is too short, or it is from another clock.\n"
        "Do not set the values below. Repeat the logs, each starting an hour after moving the clock.")


def to_set(points):
    """The T0 and correction with which the clock, which always uses the usual CURVE, fits the logs
    best, and the largest drift that this leaves in one of them"""
    t0 = round(max(15.0, min(35.0, turnover(points)[0])) * 2) / 2      # the steps of the clock's menu
    at_t0 = [g + CURVE * ((t - t0) ** 2 + v) for t, v, g, _ in points]
    w = [1 / e ** 2 for _, _, _, e in points]
    corr = round(max(-9.0, min(9.0, -sum(a * b for a, b in zip(w, at_t0)) / sum(w))), 2) + 0.0
    return t0, corr, max(abs(x + corr) for x in at_t0)


def compare(names, pc_error):
    points = []
    print("  temperature         drift in s per day    log")
    for name in names:
        d, temps = Drift(pc_error), Temperature()
        try:
            load(name, d, temps)
        except OSError as e:
            sys.exit("Cannot read %s: %s" % (name, e.strerror))
        if d.rate is None or not temps.n:
            sys.exit("%s: too short, or without exact temperatures" % name)
        t = temps.sum / temps.n
        points.append((t, max(temps.squares / temps.n - t * t, 0.0), d.rate, d.error))
        print("%5.1f C (%4.1f-%4.1f)   %+8.3f +/- %-7.3f  %s, %s" % (
            t, temps.low, temps.high, d.rate, d.error, name, span_text(d.span)))
    show_curve(points)


def show_curve(points):
    apart = max(p[0] for p in points) - min(p[0] for p in points)
    if apart < 1:
        sys.exit("\nThe average temperatures are only %.1f C apart: too little to calculate T0." % apart)
    print("\nCurve: drift = F0 - K x (T - T0)^2")
    t0, error, best = turnover(points)
    other = [turnover(points, CURVE * k)[0] for k in (1 - CURVE_ERROR, 1 + CURVE_ERROR)]
    error = math.hypot(error, max(abs(x - t0) for x in other))
    curve, curve_error, measured, good = CURVE, CURVE * CURVE_ERROR, False, True
    full = full_curve(points) if len(points) > 2 else None
    if full:
        (ft0, ft0_error), (f0, f0_error), (k, k_error) = full
        print("All three measured:  T0 = %.1f C (+/- %.1f), F0 = %+.3f s per day (+/- %.3f),\n"
              "                     K = %.4f ppm/C^2 (+/- %.4f; usual: 0.034 +/- %.3f)" % (
                  ft0, ft0_error, f0, f0_error, k * PPM, k_error * PPM, CURVE * CURVE_ERROR * PPM))
        measured = k_error <= CURVE_ERROR * CURVE and check_beta(k * PPM, k_error * PPM)[0]
        if measured:
            t0, error, best, curve, curve_error = ft0, ft0_error, f0, k, k_error
        good, text = check_beta(k * PPM, k_error * PPM)
        print(text)
    elif len(points) > 2:
        good = False
        print("WARNING: these logs do not show the curve: their temperatures are too alike, or one of them is wrong\n"
              "(thermal lag, too short, another clock). Do not set the values below.")
    if not measured:
        print("With the usual K:    T0 = %.1f C (+/- %.1f), F0 = %+.3f s per day, K = 0.034 ppm/C^2 (assumed)" % (
            t0, error, best))
        if len(points) == 2:
            print("Two logs cannot give all three. A third one at another temperature measures K too.\n"
                  "Sanity check: not possible with two logs. beta = -K is assumed, so it would always look right.")
        elif good:
            print("The usual K is more certain than these logs: use longer ones, or temperatures further apart.")
    if apart < 4 or error > 2:
        print("Not precise yet: use logs of a whole day, and averages at least 5 C apart.")
    if not 18 <= t0 <= 32:
        print("Unusual T0: typical is 20 to 30 C. Check that all logs are of the same clock and long enough.")
    set_t0, corr, left = to_set(points)
    print("\n%s on the clock or the web page: T0 %.1f C, correction %+.2f s per day" % (
        "To set" if good else "NOT RELIABLE, do not set", set_t0, corr))
    if len(points) > 2:
        print("The clock always uses K = 0.034, and these values fit that best to the logs:\n"
              "at their temperatures at most %.3f s per day (%.1f s per month) is left." % (left, left * 30))
    print("\nExpected drift in s per day (+ = fast) if the average temperature stays at T, with on the clock:")
    for line in scenario_table(best, curve, t0, set_t0, corr):
        print(line)
    print("Last column: the correction to set instead, without T0, if the clock stays at T.")
    print("\nHow sure: drift in s per day with both set, if the crystal is at an edge of what the logs allow (95 %):")
    for line in edge_table(edges(points, t0, error, curve, curve_error), best, curve, t0, set_t0, corr):
        print(line)
    print("For an edge of T0, F0 is fitted to the logs again; for an edge of K, T0 and F0 are.")


def fit_f0(points, t0, curve):
    """The drift at T0 that fits the logs best when T0 and the curve are given"""
    w = [1 / e ** 2 for _, _, _, e in points]
    return sum(a * (g + curve * ((t - t0) ** 2 + v)) for a, (t, v, g, _) in zip(w, points)) / sum(w)


def edges(points, t0, error, curve, curve_error):
    """Crystals at the edges of what the logs allow: (name, T0, F0, K) with F0, T0 or K at either end of
    its range. The range of F0 is that of the logs' average drift, with T0 and K as found."""
    f0, spread = fit_f0(points, t0, curve), 1 / math.sqrt(sum(1 / e ** 2 for _, _, _, e in points))
    out = [("F0 %+.2f" % f, t0, f, curve) for f in (f0 - spread, f0 + spread)]
    out += [("T0 %.1f" % t, t, fit_f0(points, t, curve), curve) for t in (t0 - error, t0 + error)]
    for k in (curve - curve_error, curve + curve_error):
        t, _, f = turnover(points, k)
        out.append(("K %.3f" % (k * PPM), t, f, k))
    return out


def edge_table(crystals, best, curve, t0, set_t0, corr):
    yield "%7s%10s" % ("T", "expected") + "".join("%10s" % c[0] for c in crystals) + "%15s" % "worst s/month"
    for t in range(10, 36, 5):
        both = [scenarios(t, best, curve, t0, set_t0, corr)[3]] + \
            [scenarios(t, f, k, c, set_t0, corr)[3] for _, c, f, k in crystals]
        yield "%5d C  %+8.2f" % (t, both[0]) + "".join("  %+8.2f" % b for b in both[1:]) + \
            "%15.1f" % (max(abs(b) for b in both) * 30)


def scenarios(t, best, curve, t0, set_t0, corr):
    """Drift at temperature t in s per day: crystal alone, with only T0, with only the correction, with both;
    and the correction that would suit t without T0"""
    alone = best - curve * (t - t0) ** 2
    comp = CURVE * (t - set_t0) ** 2                    # what the clock adds with T0 set
    return alone, alone + comp, alone + corr, alone + comp + corr, max(-9.0, min(9.0, -alone)) + 0.0


def scenario_table(best, curve, t0, set_t0, corr):
    yield "%7s%10s%10s%11s%11s%13s" % ("T", "nothing", "only T0", "only corr.", "both", "correction")
    yield "%7s%10s%10s%11s%11s%13s" % ("", "set", "%.1f C" % set_t0, "%+.2f" % corr, "(to set)", "for T alone")
    for t in range(10, 36, 5):
        yield "%5d C  %+8.2f  %+8.2f  %+9.2f  %+9.2f  %+11.2f" % ((t,) + scenarios(t, best, curve, t0, set_t0, corr))


def predicted(seconds, pc_error):
    """The uncertainty that a measurement of this length will show, in s per day"""
    n = seconds / PERIOD
    return uncertainty(SCATTER ** 2, n * seconds ** 2 / 12, 0.0, seconds, pc_error)


def time_for(error, pc_error):
    """How long a measurement must run for this uncertainty, in s"""
    low, high = 60.0, 1e9
    while high / low > 1.0001:
        middle = math.sqrt(low * high)
        low, high = (middle, high) if predicted(middle, pc_error) > error else (low, middle)
    return high


def predict(pc_error):
    hour = 3600
    print("Uncertainty that make drift will show (95 %%), with this computer's time right to %g ms:\n" % (pc_error * 1000))
    print("  run time        ppm     s per day   s per month")
    for name, t in (("10 min", 600), ("30 min", 1800), ("1 hour", hour), ("2 hours", 2 * hour), ("4 hours", 4 * hour),
                    ("8 hours", 8 * hour), ("12 hours", 12 * hour), ("1 day", DAY), ("2 days", 2 * DAY),
                    ("3 days", 3 * DAY), ("1 week", 7 * DAY), ("2 weeks", 14 * DAY), ("30 days", 30 * DAY)):
        e = predicted(t, pc_error)
        print("  %-9s +/- %-7.3g +/- %-6.2g +/- %-.2g" % (name, e * PPM, e, e * 30))
    print("\nThe \"?\" after the best correction goes away after %s (+/- %.3f s per day)." % (
        span_text(time_for(SETTLED, pc_error)), SETTLED))
    print("After %s the uncertainty is below half a step of the correction (%.3f s per day):\n"
          "running longer than that hardly improves what you can set." % (span_text(time_for(STEP / 2, pc_error)), STEP / 2))
    print("\nNot included: temperature. The result is for the average temperature while it ran. For example, at 5 C\n"
          "from T0, 1 C more or less changes the drift by about %.2f ppm (%.2f s per day). So run it for whole\n"
          "days, at the temperature where the clock will stay, or set T0 (make t0)." % (10 * CURVE * PPM, 10 * CURVE))


def synchronized():
    try:
        r = subprocess.run(["timedatectl", "show", "-p", "NTPSynchronized", "--value"],
                           capture_output=True, text=True, timeout=5)
        return {"yes": True, "no": False}.get(r.stdout.strip())
    except (OSError, subprocess.SubprocessError):
        return None


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("port", nargs="?", default="/dev/ttyUSB0")
    p.add_argument("--hours", type=float, help="stop after this time (default: Ctrl+C)")
    p.add_argument("--log", help="CSV file; if it exists, the measurement in it goes on")
    p.add_argument("--pc-error", type=float, default=0.010, metavar="S",
                   help="how far this computer's time may be off, in seconds (default 0.010)")
    p.add_argument("--compare", nargs="+", metavar="LOG",
                   help="do not measure: calculate T0 from logs made at different temperatures")
    p.add_argument("--predict", action="store_true",
                   help="do not measure: show how precise the result will be after how long")
    a = p.parse_args()
    if not a.pc_error > 0:
        p.error("--pc-error must be more than 0")
    if a.predict:
        predict(a.pc_error)
        return
    if a.compare:
        if len(a.compare) < 2:
            p.error("--compare needs at least two logs")
        compare(a.compare, a.pc_error)
        return

    d, corr, log, seen, temps, t0 = Drift(a.pc_error), None, None, 0, Temperature(), None
    if a.log:
        fields = FIELDS
        new = not os.path.exists(a.log) or not os.path.getsize(a.log)
        if not new:
            fields, corr, seen = load(a.log, d, temps)
            with open(a.log, "rb+") as f:       # complete the last line if it was cut off
                f.seek(-1, 2)
                if f.read(1) != b"\n":
                    f.write(b"\n")
        log = csv.DictWriter(open(a.log, "a", newline="", buffering=1), fields, extrasaction="ignore",
                             lineterminator="\n")
        if new:
            log.writeheader()
        else:
            print("Going on with %d reports from %s" % (seen, a.log))
            if "adc" not in fields:
                print("That log has no exact temperatures. For those, start a new one.")
    ok = synchronized()
    if ok is False:
        print("WARNING: this computer's time is not synchronized, so the result will be wrong.")
    elif ok is None:
        print("Make sure that this computer's time is synchronized with the internet.")
    print("Listening on %s. Ctrl+C ends it and shows the result.\n" % a.port)
    print(HEADER)
    tty, begin, shown = sys.stdout.isatty(), time.monotonic(), 0
    steps = [60, 120, 300, 600, 1200, 1800]
    try:
        for pc, text in reports(a.port):
            if pc is None:
                print("\r\033[K" * tty + "No report. Is the clock on, with the report in its firmware, "
                      "and no other program using the port?")
                continue
            r = parse(text)
            if not r:
                if OLD.search(text):
                    sys.exit("This clock's firmware does not send exact times yet. Update it: make flash")
                continue
            clock, temp, t0 = r["clock"], r["temperature"], r["t0"]
            corr = r["correction"] if r["correction"] is not None else corr
            temps.add(temp)
            if log:
                log.writerow({**r, "computer": "%.4f" % pc, "clock": "%.3f" % clock,
                              "temperature": "%.2f" % temp if temp is not None else ""})
            note = d.add(pc, clock, corr or 0.0, r["done"], r["up"])
            if note:
                print("\r\033[K" * tty + "%10s   %s" % (span_text(d.span), note))
            line = row(d, clock, pc, corr, temp, temps, t0)
            mark = int(d.span // 3600) + len(steps) if d.span >= 3600 else sum(d.span >= s for s in steps)
            if mark > shown:
                shown = mark
                print("\r\033[K" * tty + line)
            elif tty:
                print("\r\033[K" + line, end="", flush=True)
            if a.hours and time.monotonic() - begin >= a.hours * 3600:
                break
    except KeyboardInterrupt:
        pass
    print("\n")
    summary(d, corr, temps, t0)


if __name__ == "__main__":
    main()
