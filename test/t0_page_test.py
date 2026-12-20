# SPDX-FileCopyrightText: 2026 The Bootloader
# SPDX-License-Identifier: Apache-2.0
"""Checks that web/t0.html calculates exactly what make t0 (tools/drift.py --compare) does: the same text
for the same logs. Runs the page's calculation in headless Chrome; skipped without Chrome."""
import contextlib
import html
import io
import json
import math
import os
import random
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path.insert(0, os.path.join(ROOT, "tools"))
import drift  # noqa: E402

chrome = next((shutil.which(c) for c in ("google-chrome", "chromium", "chromium-browser") if shutil.which(c)), None)
if not chrome:
    print("t0.html: skipped, no Chrome or Chromium")
    sys.exit(0)


def adc_for(t):
    r = math.exp(3950 * (1 / (t + 273.15) - 1 / 298.15))
    return round(1023 * r / (1 + r))


def make_log(temp, hours, seed, off=0.0, swing=1.5, k=0.034, t0=24.0, f0=-0.4, every=10, corr=0.0, jump_at=None):
    """A log of a clock with this crystal, as make drift writes it"""
    rnd, rows, diff, done = random.Random(seed), ["computer,clock,correction,done,up,adc,temperature,t0"], 0.37, 0.0
    begin = 1797000000 + seed * 3 * drift.DAY
    s = 0
    while s < hours * 3600:
        t = temp + swing * math.sin(2 * math.pi * s / drift.DAY + seed)
        a = adc_for(t)
        diff += (f0 + off - k / drift.PPM * (t - t0) ** 2) * every / drift.DAY
        if corr and s and s % drift.DAY < every:            # a nightly correction, reported in done
            diff += corr
            done += corr
        if jump_at is not None and s == jump_at * 3600:      # the clock set by hand
            diff += 3.0
        pc = begin + s + 0.002 + rnd.random() * 0.002
        clock = math.floor((begin + s + diff - rnd.random() * 0.01 + 0.005) * 1000) / 1000
        if rnd.random() < 0.002:
            pc += 0.4                                        # a late report
        rows.append("%.4f,%.3f,%.1f,%.2f,%d,%d,%.2f," % (pc, clock, corr, done, s + 30, a, drift.degrees(a)))
        s += every
    if seed % 2:
        rows.append("1797000000.1234,17970")                 # cut off when make drift ended
    return "\n".join(rows) + "\n"


logs = {
    "cool.csv": make_log(12, 24, 1), "mid.csv": make_log(20, 24, 2), "warm.csv": make_log(29, 24, 3),
    "hot.csv": make_log(33, 30, 4, swing=3), "mid-wrong.csv": make_log(20, 24, 5, off=0.15),
    "short.csv": make_log(16, 3, 6), "corrected.csv": make_log(26, 50, 7, corr=-0.35, jump_at=20),
    "same.csv": make_log(20.4, 24, 8), "old.csv": "computer,clock,correction\n1,2,0\n", "steep.csv": make_log(29, 24, 9, k=0.05),
}
mine = os.path.join(ROOT, "drift-bedroom.csv")         # the user's real log, if there: read only
if os.path.exists(mine):
    with open(mine) as f:
        logs["drift-bedroom.csv"] = f.read()
cases = [["cool.csv", "mid.csv", "warm.csv"], ["cool.csv", "warm.csv"], ["cool.csv", "mid.csv", "warm.csv", "hot.csv"],
         ["cool.csv", "mid-wrong.csv", "warm.csv"], ["short.csv", "corrected.csv", "hot.csv"], ["mid.csv", "same.csv"],
         ["mid.csv", "same.csv", "mid.csv"], ["cool.csv", "old.csv"], ["cool.csv", "mid.csv", "steep.csv"], ["cool.csv"]]
if "drift-bedroom.csv" in logs:
    cases += [["drift-bedroom.csv", "cool.csv"], ["cool.csv", "drift-bedroom.csv", "warm.csv"]]
formats = [("%.1f", 25.25), ("%.2f", 0.125), ("%.2f", 0.375), ("%+.2f", -0.0), ("%+.2f", -0.001), ("%+8.3f", 2.0005),
           ("%-7.3f", 0.0125), ("%5.1f", -3.05), ("%4.1f", 9.95), ("%5d", 10), ("%02d", 7), ("%.4f", -0.03400005), ("%.0f", 2.5),
           ("%+.3f", 1e-7), ("%13s", "for T alone"), ("%.1f", 0.05), ("%.2f", 1.005), ("%+11.2f", -9.0)]
rounds = [2.5, 3.5, -0.5, 24.75 * 2, 0.125, 1.005, -0.004]

with tempfile.TemporaryDirectory() as tmp:
    want = []
    for case in cases:
        names = []
        for n in case:
            path = os.path.join(tmp, n)
            if not os.path.exists(path):
                with open(path, "w") as f:
                    f.write(logs[n])
            names.append(path)
        out, err = io.StringIO(), None
        with contextlib.redirect_stdout(out):
            try:
                drift.compare(names, 0.010) if len(case) > 1 else None
            except SystemExit as e:
                err = str(e.code).lstrip("\n").replace(tmp + os.sep, "")
        text = out.getvalue().replace(tmp + os.sep, "")
        want.append((text, err))
    with open(os.path.join(ROOT, "web", "t0.html")) as f:
        page = f.read()
    core = page.split('<script id="core">', 1)[1].split("</script>", 1)[0]
    harness = "<!DOCTYPE html><pre id=o></pre><script>" + core + """
const logs = %s, cases = %s, formats = %s, rounds = %s;
const out = cases.map(c => { const r = analyse(c.map(name => ({ name, text: logs[name] })), 0.010);
  return c.length > 1 ? [r.text, r.error] : [r.error === null ? r.text : 'error', null]; });
document.getElementById('o').textContent = JSON.stringify({ out, formats: formats.map(([f, v]) => fmt(f, v)),
  rounds: rounds.map(x => [pyRound(x), pyRound(x, 2)]) });
</script>""" % (json.dumps(logs), json.dumps(cases), json.dumps(formats), json.dumps(rounds))
    with open(os.path.join(tmp, "h.html"), "w") as f:
        f.write(harness)
    run = subprocess.run([chrome, "--headless", "--disable-gpu", "--user-data-dir=" + os.path.join(tmp, "p"),
                          "--dump-dom", "file://" + os.path.join(tmp, "h.html")], capture_output=True, text=True, timeout=120)
    dom = run.stdout
    got = json.loads(html.unescape(dom.split("<pre id=\"o\">", 1)[1].split("</pre>", 1)[0]))
    # the page itself, with its made-up logs
    page_run = subprocess.run([chrome, "--headless", "--disable-gpu", "--window-size=1000,3000", "--virtual-time-budget=5000",
                               "--user-data-dir=" + os.path.join(tmp, "q"), "--dump-dom",
                               "file://" + os.path.abspath(os.path.join(ROOT, "web", "t0.html")) + "#example"],
                              capture_output=True, text=True, timeout=120).stdout

failures = checks = 0


def ok(cond, what):
    global failures, checks
    checks += 1
    if not cond:
        failures += 1
        print("  FAIL: " + what)


for case, (text, err), (jtext, jerr) in zip(cases, want, got["out"]):
    if len(case) == 1:
        ok(jtext.startswith("  temperature") and "Curve" not in jtext, "one log: %s" % jtext)
        continue
    ok(jtext == text, "%s: the page says\n%s\nmake t0 says\n%s" % (case, jtext, text))
    ok(jerr == err, "%s: error %r, make t0: %r" % (case, jerr, err))
for (f, v), j in zip(formats, got["formats"]):
    ok(j == f % v, "%s %% %r: %r, Python %r" % (f, v, j, f % v))
for x, (a, b) in zip(rounds, got["rounds"]):
    ok(a == round(x) and b == round(x, 2), "round(%r): %s %s" % (x, a, b))
texts = [t for t, _ in want]
ok(any("All three measured" in t and "To set on" in t for t in texts) and any("NOT RELIABLE" in t for t in texts)
   and any("Two logs cannot" in t for t in texts) and any(e for _, e in want), "the cases cover the outcomes")
ok("To set on the clock" in page_run and page_run.count("<svg") >= 5 and "Made-up example" in page_run
   and "nothing set" in page_run, "the page with its example: %d charts" % page_run.count("<svg"))
print("t0.html: %d checks, %d failures" % (checks, failures))
sys.exit(failures != 0)
