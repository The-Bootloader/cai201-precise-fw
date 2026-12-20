# SPDX-FileCopyrightText: 2026 The Bootloader
# SPDX-License-Identifier: Apache-2.0
"""Tests tools/drift.py with made-up clocks of known drift."""
import os
import random
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
from drift import CURVE, DAY, Drift, Temperature, best_correction, degrees, full_curve, parse, row, to_set, turnover

failures = checks = 0
START = 1.7e9 - 1.7e9 % DAY + 12 * 3600             # noon


def ok(cond, what):
    global failures, checks
    checks += 1
    if not cond:
        failures += 1
        print("  FAIL: " + what)


def run(rate, hours, corr=0.0, seed=1, late=0.0, jumps=(), gap=None, usb=0.016, wander=0.0, says=True, restart=None):
    """A report every 10 s, its time 0 to 10 ms late, with a varying delay on the way."""
    rnd, d, notes, moved, night, todo = random.Random(seed), Drift(), [], 0.0, None, list(jumps)
    done, started = 0.0, START - 100
    t = START
    while t < START + hours * 3600:
        t += 10.0 + 0.02
        if gap and gap[0] <= (t - START) / 3600 < gap[1]:
            continue
        if todo and (t - START) / 3600 >= todo[0][0]:
            moved += todo.pop(0)[1]
        clock = t + 0.37 + rate * (t - START) / DAY + moved
        if corr and clock % DAY >= 3 * 3600 + 30 and night != clock // DAY and clock - START > 13 * 3600:
            night = clock // DAY
            moved += corr
            done += corr
            clock += corr
        delay = 0.002 + rnd.random() * usb + (rnd.random() * 0.5 if rnd.random() < late else 0)
        delay += wander * ((t - START) / 3600 / hours)
        if restart and (t - START) / 3600 >= restart:
            restart, done, started = None, 0.0, t
        n = d.add(t + delay, int((clock - rnd.random() * 0.01) * 1000) / 1000, corr,
                  *((round(done, 2), int(t - started)) if says else ()))
        if n:
            notes.append(n)
    return d, notes


def near(d, rate, most, what):
    ok(d.rate is not None and abs(d.rate - rate) <= d.error, "%s: %s not within +/- %s of %s" % (what, d.rate, d.error, rate))
    ok(d.error < most, "%s: uncertainty %s" % (what, d.error))


for rate in (0.0, 2.5, -8.9, 0.07):
    for seed in range(5):
        near(run(rate, 1, seed=seed)[0], rate, 0.6, "1 hour, %s s/day" % rate)
        near(run(rate, 24, seed=seed)[0], rate, 0.03, "1 day, %s s/day" % rate)
errors = [run(1.0, h)[0].error for h in (0.1, 0.5, 2, 8, 24)]
ok(errors == sorted(errors, reverse=True), "more precise with time")
d, n = run(1.0, 24, late=0.02)
near(d, 1.0, 0.04, "late reports"); ok(d.dropped > 20 and not n, "late reports are ignored")
for corr, says in ((-0.1, False), (0.1, False), (-3.4, False), (9.0, False), (0.01, True), (-0.04, True), (0.1, True), (-3.42, True), (9.0, True)):
    d, n = run(-corr + 0.03, 72, corr=corr, says=says)
    near(d, -corr + 0.03, 0.02, "nightly correction %s" % corr)
    ok(len(n) == 3 and all("nightly" in x for x in n) and len(d.sections) == 1, "3 nights: %s" % n)
d, n = run(-1.97, 72, corr=2.0, restart=40)
near(d, -1.97, 0.02, "clock restarted"); ok(len(n) == 4 and len(d.sections) == 1, "noticed: %s" % n)
d = Drift()             # on for 10 minutes with a correction, moved, then on for longer than before
for t in list(range(0, 600, 10)) + list(range(7200, 50000, 10)):
    first = t < 600
    x = d.add(START + t, START + t + 3 * t / DAY + (-3 if t >= 300 else 0), -3.0, -3.0 if 300 <= t < 600 else 0.0, t + 50 if first else t - 5000)
    ok(x == ("nightly correction -3.00 s" if t == 300 else "clock restarted" if t == 7200 else ""), "moved: %r at %d" % (x, t)) if x or t in (300, 7200) else None
near(d, 3.0, 0.05, "moved between sessions"); ok(len(d.sections) == 1, "one measurement")
d = Drift()             # not watched for 10 hours, the running time counted 0.4 % too slowly
for t in list(range(0, 7200, 10)) + list(range(43200, 60000, 10)):
    x = d.add(START + t, START + t + 3 * t / DAY - 3, -3.0, -3.0, 5000 + t * 0.996)
    ok(not x, "no restart: " + x) if x or t == 43200 else None
near(d, 3.0, 0.05, "not watched for a while")
d, n = run(2.0, 24, jumps=[(5, -1.3), (12, 3600)])
near(d, 2.0, 0.05, "clock set twice"); ok(len(n) == 2 and len(d.sections) == 3, "both noticed: %s" % n)
d, n = run(-6.0, 24, gap=(4, 14))
near(d, -6.0, 0.03, "10 hours without reports"); ok(not n, "no jump after the pause: %s" % n)
near(run(0.0, 24, wander=0.015)[0], 0.0, 0.03, "computer's time wanders by 15 ms")

new = ("\r\ntime 2026-12-16 Wed 18:25:31.114, up 1:00:01\r\ncorr -3.42 s/d, done -6.84 s\r\n"
       "adc temp 500 avg 501 = +23 C, light 265 avg 265 lvl 3, vcc 5009 mV\r\n")
r = parse(new)
ok(r and abs(r["clock"] % DAY - (18 * 3600 + 25 * 60 + 31.114 + 0.005)) < 1e-4 and r["correction"] == -3.42 and
   r["done"] == -6.84 and r["up"] == 3601 and r["adc"] == 501 and abs(r["temperature"] - 25.93) < 0.02, "report read: %s" % (r,))
ok(r["t0"] is None, "T0 not set")
for shown in ("+14 C", "+32 C", "-3 C", "+73 F"):       # the clock's temperature setting changes only this
    x = parse(new.replace("+23 C", shown))
    ok(x == r, "displayed temperature %s is not used: %s" % (shown, x))
r = parse(new.replace("\r\ncorr", "\r\ndrift auto off, corr").replace("6.84 s", "6.84 s, no sync"))
ok(r["correction"] == -3.42 and r["done"] == -6.84, "firmware with automatic correction: %s" % (r,))
r = parse(new.replace("s/d, done", "s/d, T0 26.5 C +0.12 s/d, done"))
ok(r["t0"] == 26.5 and r["correction"] == -3.42 and r["done"] == -6.84, "report with T0: %s" % (r,))
temps, d = Temperature(), run(2.0 - CURVE * 50, 24)[0]
temps.add(15.0), temps.add(25.0)
ok(abs(best_correction(d, temps, 25.0) + 2.0) <= d.error, "with T0: the correction at T0, %s" % best_correction(d, temps, 25.0))
for adc, t in ((998, -40), (738, 5), (569, 20), (456, 30), (310, 45)):          # the firmware's table
    ok(abs(degrees(adc) - t) < 0.15, "temperature at %d: %s, not %s" % (adc, degrees(adc), t))
ok(parse("rx light 265-265") is None and parse("time 2026-13-40 Wed 18:25:31.11") is None, "nonsense refused")
ok(parse(new[1:]) is None and parse("x" + new) is None, "refused without the mark at the start")
ok(parse(new.replace(".114", ".11")) is None, "old firmware refused")
def at(t, t0, v=0.0, error=0.02, off=0.0):
    return t, v, 1.3 - CURVE * ((t - t0) ** 2 + v) + off, error


for t0 in (20, 25, 29):
    x, e, best = turnover([at(23, t0, 1.5), at(16, t0, 0.2)])
    ok(abs(x - t0) < 1e-6 and abs(best - 1.3) < 1e-6 and 0.5 < e < 1, "T0 from two logs: %s +/- %s, %s" % (x, e, best))
x, e, best = turnover([at(23, 25, off=0.015), at(16, 25, off=-0.015), at(28, 25)])
ok(abs(x - 25) < e, "T0 from three logs: %s +/- %s" % (x, e))
def curve_log(t, t0, k, v=0.0, error=0.02, off=0.0):
    return t, v, 1.3 - k * CURVE * ((t - t0) ** 2 + v) + off, error


for t0, k in ((20, 0.85), (25, 1.0), (29, 1.2), (24, 1.15)):
    for logs in ([(12, 0.3), (20, 1.5), (29, 0.0)], [(10, 2.0), (17, 0.1), (24, 1.0), (31, 0.4)]):
        points = [curve_log(t, t0, k, v) for t, v in logs]
        (x, xe), (f, fe), (c, ce) = full_curve(points)
        ok(abs(x - t0) < 1e-6 and abs(f - 1.3) < 1e-6 and abs(c / CURVE - k) < 1e-6, "full curve: %s %s %s" % (x, f, c))
        s0, corr, left = to_set(points)
        ok(left < 0.12 and abs(s0 - t0) < 3, "to set: %s %s, left %s" % (s0, corr, left))
s0, corr, left = to_set([curve_log(t, 25.2, 1.0) for t in (12, 20, 29)])
ok(s0 == 25.0 and left < 0.015, "T0 in the half degrees of the menu: %s %s, left %s" % (s0, corr, left))
ok(to_set([curve_log(t, 25, 1.0) for t in (12, 20, 29)])[:2] == (25.0, -1.3), "to set with the usual curve")
random.seed(1)
inside = [0, 0, 0]
for _ in range(2000):           # the errors given are 95 %: 2 sigma
    r = full_curve([curve_log(t, 25, 1.1, off=random.gauss(0, 0.005), error=0.01) for t in (12, 20, 29)])
    for i, true in enumerate((25, 1.3, 1.1 * CURVE)):
        inside[i] += abs(r[i][0] - true) <= r[i][1]
ok(all(1840 <= n <= 1960 for n in inside), "95 %% ranges of the curve: %s of 2000" % inside)
ok(full_curve([curve_log(t, 25, 1.0) for t in (15, 25, 25)]) is None, "three logs at two temperatures")
ok(full_curve([curve_log(t, 25, -1.0) for t in (15, 20, 25)]) is None, "curve the wrong way round")
import contextlib, io
import drift
for logs, want, no in (((12, 20, 29), ("All three measured", "T0 = 25.0 C", "K = 0.0374"), "usual K"),
                       ((12, 29), ("Two logs cannot", "assumed", "not possible with two logs", "To set on"), "All three"),
                       ((20, 22, 24), ("All three measured", "The usual K is more certain", "To set on"), "WARNING"),
                       ((15, 25, 25), ("do not show the curve", "NOT RELIABLE"), "All three")):
    with contextlib.redirect_stdout(io.StringIO()) as out:
        drift.show_curve([curve_log(t, 25, 1.1) for t in logs])
    ok(all(w in out.getvalue() for w in want) and no not in out.getvalue(), "make t0 with %s: %s" % (logs, out.getvalue()))
# the check of beta: the formula with two of the logs and the T0 found gives the same as the fit
points = [curve_log(t, 24, 1.1, v) for t, v in ((12, 0.4), (20, 1.5), (29, 0.1))]
(x, _), _, (k, _) = full_curve(points)
for (t1, v1, g1, _), (t2, v2, g2, _) in ((points[0], points[1]), (points[0], points[2]), (points[1], points[2])):
    beta = (g1 - g2) / ((t1 - x) ** 2 + v1 - (t2 - x) ** 2 - v2)
    ok(abs(beta + k) < 1e-9, "beta from two logs: %s, not %s" % (beta, -k))
for k, error, believe, want in ((0.034, 0.002, True, "good"), (0.030, 0.001, True, "good"), (0.040, 0.001, True, "good"),
                                (0.043, 0.001, True, "slightly"), (0.027, 0.001, True, "slightly"), (0.050, 0.012, True, "too short"),
                                (0.050, 0.002, False, "far outside"), (0.020, 0.002, False, "far outside"), (0.002, 0.001, False, "thermal lag")):
    got = drift.check_beta(k, error)
    ok(got[0] == believe and want in got[1], "beta %s +/- %s: %s" % (-k, error, got))
for skew, want, no in ((0.0, "To set on", "WARNING"), (0.15, "NOT RELIABLE", "To set on"), (-0.15, "NOT RELIABLE", "To set on")):
    with contextlib.redirect_stdout(io.StringIO()) as out:          # one log is wrong by 0.15 s per day
        drift.show_curve([curve_log(12, 25, 1.0, error=0.01), curve_log(20, 25, 1.0, error=0.01, off=skew), curve_log(28, 25, 1.0, error=0.01)])
    ok(want in out.getvalue() and no not in out.getvalue(), "a log wrong by %s: %s" % (skew, out.getvalue()))
for hours in (0.5, 2, 24, 72):          # make drift-predict says what make drift will show
    got, want = drift.predicted(hours * 3600, 0.010), run(1.0, hours)[0].error
    ok(abs(got / want - 1) < 0.1, "predicted after %s h: %s, shown: %s" % (hours, got, want))
for error in (0.5, drift.SETTLED, 0.005):
    ok(abs(drift.predicted(drift.time_for(error, 0.010), 0.010) / error - 1) < 0.001, "time for %s s per day" % error)
with contextlib.redirect_stdout(io.StringIO()) as out:
    drift.predict(0.010)
ok("1 day" in out.getvalue() and "goes away after 19:" in out.getvalue(), "make drift-predict: " + out.getvalue())
# the table of what each setting leaves: nothing, only T0, only the correction, both, correction for T alone
got = drift.scenarios(30, -0.3, CURVE, 25, 25, 0.3)
ok(all(abs(a - b) < 1e-12 for a, b in zip(got, (-0.3 - 25 * CURVE, -0.3, -25 * CURVE, 0.0, 0.3 + 25 * CURVE))), "scenarios: %s" % (got,))
ok(drift.scenarios(5, -8, 2 * CURVE, 25, 25, 8)[4] == 9.0, "correction for T alone stays within 9 s per day")
lines = list(drift.scenario_table(-0.3, CURVE, 25, 25.5, 0.31))
ok(len(lines) == 8 and "25.5 C" in lines[1] and "+0.31" in lines[1] and lines[2].startswith("   10 C"), "scenario table: %s" % lines)
# the edges of what the logs allow: each fits the logs, and they spread around the result
points = [curve_log(t, 25, 1.0, error=0.02) for t in (12, 20, 28)]
(x, xe), (f, _), (k, ke) = full_curve(points)
crystals = drift.edges(points, x, xe, k, ke)
ok([c[0][:2] for c in crystals] == ["F0", "F0", "T0", "T0", "K ", "K "], "edges: %s" % crystals)
ok(abs(crystals[2][1] - (x - xe)) < 1e-9 and abs(crystals[3][1] - (x + xe)) < 1e-9, "T0 edges: %s" % crystals)
ok(abs(crystals[4][3] - (k - ke)) < 1e-12 and abs(crystals[5][3] - (k + ke)) < 1e-12, "K edges: %s" % crystals)
ok(abs(crystals[1][2] - crystals[0][2] - 2 * 0.02 / 3 ** 0.5) < 1e-9, "F0 edges: the logs' average, +/- %s" % crystals)
lines = list(drift.edge_table(crystals, f, k, x, 25.0, -f))
ok(len(lines) == 7 and "worst s/month" in lines[0] and all(abs(float(l.split()[2])) < 0.015 for l in lines[1:]),
   "with both set as found, the expected drift is near 0: %s" % lines)
ok(float(lines[-1].split()[-1]) > float(lines[3].split()[-1]), "less sure far from the logs: %s" % lines)
def fake(port):                 # the whole program, up to the result at the end
    for i in range(200):
        s = i * 10
        yield START + s, new.replace("18:25:31", "%02d:%02d:%02d" % (s // 3600, s // 60 % 60, s % 60)).replace(
            "s/d, done", "s/d, T0 26.5 C +0.12 s/d, done")
drift.reports, sys.argv = fake, ["drift.py"]
with contextlib.redirect_stdout(io.StringIO()) as out:
    drift.main()
ok("Best correction" in out.getvalue() and "T0 is set to 26.5 C" in out.getvalue(), "result at the end: " + out.getvalue()[-600:])
for rate, hours, want in ((2.5, 24, (" -2.50 ", "+28.9", "(-1.00)", "+75.0", "+23.4 C")), (2.5, 1, ("? ", "(-1.00)")), (-20, 24, (" +9.00 ", "-231.5"))):
    line = row(run(rate, hours)[0], START, START, -1.0, 23.42, Temperature(), None)
    ok(all(w in line for w in want), "display: %s not in %s" % (want, line))
print("drift.py: %d checks, %d failures" % (checks, failures))
sys.exit(failures != 0)
