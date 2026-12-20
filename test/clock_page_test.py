# SPDX-FileCopyrightText: 2026 The Bootloader
# SPDX-License-Identifier: Apache-2.0
"""Runs web/clock.html's sending in headless Chrome, in English and French, with screen frames at 60 Hz made
by a timer: no script errors, the messages of a whole send and the next, the right number of flashes, and that
the last flash begins on the second shown (also for a time entered by hand, with seconds).
Skipped without Chrome. (The bits of the signal: test/light_vectors.sh and the simulator.)"""
import html
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
chrome = next((shutil.which(c) for c in ("google-chrome", "chromium", "chromium-browser") if shutil.which(c)), None)
if not chrome:
    print("clock.html: skipped, no Chrome or Chromium")
    sys.exit(0)

DRIVE = """<script>
const FLASHES = %d;
window.requestAnimationFrame = cb => setTimeout(() => cb(performance.now()), 1000 / 60);
const seen = [], counts = [], late = [];
let shift = 0;                     /* ms from this device's time to the time being sent */
addEventListener('error', e => seen.push('ERROR ' + e.message));
addEventListener('load', () => {
  document.getElementById('speed').value = '50';
  if (location.search === '?own') {
    const s = document.getElementById('source'), o = document.getElementById('own');
    s.value = '1'; s.dispatchEvent(new Event('change', { bubbles: true }));
    o.value = '2031-05-06T07:08:09'; o.dispatchEvent(new Event('input', { bubbles: true }));
    shift = new Date(o.value).getTime() - Date.now();
    seen.push('header ' + document.getElementById('tNow').textContent);
  }
  document.getElementById('go').click();
  let last = '', flashes = 0, lit = false;
  setInterval(() => {
    const phase = document.getElementById('phase').dataset.phase;
    const s = [phase, document.getElementById('secs').textContent, document.getElementById('phase').textContent,
      document.getElementById('say').textContent, document.getElementById('sets').textContent].join(' | ');
    if (s !== last) { if (phase === 'check' && !last.startsWith('check')) { counts.push(flashes); flashes = 0; } seen.push(last = s); }
    const now = document.getElementById('sq').classList.contains('lit');
    if (now && !lit && ++flashes === FLASHES) {
      const d = new Date(Date.now() + shift);
      late.push([d.getHours(), d.getMinutes(), d.getSeconds(), d.getMilliseconds(), document.getElementById('sets').textContent]);
    }
    lit = now;
  }, 4);
  setTimeout(() => { seen.push('alarm choices ' + document.getElementById('count').options.length);
    const p = document.createElement('pre'); p.id = 'out';
    p.textContent = JSON.stringify({ seen, counts, late }); document.body.append(p); }, 30000);
});
</script>"""
# time only: preamble 8 + start 1 + 4 per byte (length, flags, 6 for the time, 2 CRC) + the last flash
FLASHES = 8 + 1 + 4 * 10 + 1
DRIVE = DRIVE % FLASHES

failures = checks = 0


def ok(cond, what):
    global failures, checks
    checks += 1
    if not cond:
        failures += 1
        print("  FAIL: " + what)


import json  # noqa: E402
import re  # noqa: E402
with open(os.path.join(ROOT, "web", "clock.html")) as f:
    page = f.read()
with tempfile.TemporaryDirectory() as tmp:
    with open(os.path.join(tmp, "c.html"), "w") as f:
        f.write(page.replace("<head>", "<head>" + DRIVE, 1))
    for lang, done, query in (("en", "Did it beep? | Did the clock beep?", ""), ("fr", "A-t-elle bipé ? | L’horloge a-t-elle bipé ?", ""),
                              ("en", "Did it beep? | Did the clock beep?", "?own")):
        dom = subprocess.run([chrome, "--headless", "--disable-gpu", "--user-data-dir=" + os.path.join(tmp, "p" + lang),
                              "--virtual-time-budget=32000", "--dump-dom", "file://" + os.path.join(tmp, "c.html") + query + "#" + lang],
                             capture_output=True, text=True, timeout=120).stdout
        if '<pre id="out">' not in dom:
            ok(False, "%s: no result" % lang)
            continue
        r = json.loads(html.unescape(dom.split('<pre id="out">', 1)[1].split("</pre>", 1)[0]))
        seen = r["seen"]
        lang += query
        ok(not any(s.startswith("ERROR") for s in seen), "%s: script error: %s" % (lang, seen))
        ready = [s.split(" | ")[1] for s in seen if s.startswith("ready") and s.split(" | ")[1]]
        ok(ready == ["5", "4", "3", "2", "1"], "%s: counts down 5 to 1: %s" % (lang, seen))
        sending = [int(s.split(" | ")[1]) for s in seen if s.startswith("sending")]
        ok(len(sending) > 5 and sending[:4] == sorted(sending[:4], reverse=True), "%s: seconds left while sending: %s" % (lang, sending))
        ok("alarm choices 5" in seen, "%s: the page's other lists are untouched" % lang)
        ok(sum(s.startswith("check | — | " + done) for s in seen) >= 2, "%s: a whole send and the next one: %s" % (lang, seen))
        ok(len(r["counts"]) >= 2 and all(c == FLASHES for c in r["counts"]),
           "%s: %d flashes in each send: %s" % (lang, FLASHES, r["counts"]))
        # within a frame and the 4 ms polling, after the second
        def hms(text):
            m = re.search(r"(\d\d):(\d\d):(\d\d)( [AP]M)?$", text)
            return m and ((int(m[1]) % 12 + 12 * (m[4] == " PM") if m[4] else int(m[1])), int(m[2]), int(m[3]))
        def error(x):                  # ms, + = late; frames are up to half a frame off, the polling 4 ms
            h, m, sec = hms(x[4]) or (0, 0, 0)
            return ((x[0] - h) * 3600 + (x[1] - m) * 60 + x[2] - sec + 43200) % 86400 * 1000 - 43200000 + x[3]
        ok(len(r["late"]) >= 2 and all(-12 < error(x) < 25 for x in r["late"]),
           "%s: last flash begins on the second shown (h, m, s, ms, shown): %s" % (lang, r["late"]))
        sets = [s.rsplit(" | ", 1)[1] for s in seen if s.startswith("sending")]
        ok(sets and all(hms(x) for x in sets), "%s: the time sent, with seconds: %s" % (lang, sets[:1]))
        if query:
            ok(any(s.startswith("header ") and "07:08:09" in s for s in seen), "%s: header shows the time entered: %s" % (lang, seen[:2]))
            # 5 s to get ready, then the message (about 5 s at 50 ms): the time entered, run on
            ok(sets and hms(sets[0]) and hms(sets[0])[:2] == (7, 8) and 15 <= hms(sets[0])[2] <= 30,
               "%s: the time entered runs on: %s" % (lang, sets[:1]))
print("clock.html: %d checks, %d failures" % (checks, failures))
sys.exit(failures != 0)
