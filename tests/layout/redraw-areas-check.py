#!/usr/bin/env python3
"""Random pages changed at random: what is drawn again after each change must
cover everything the change altered, and not be the whole window each time
(VitaSurf).

After every step the whole window is drawn, and only the areas the browser
asked for are copied from it to what was on the screen before: a difference
left is a stale area, seen on the console as one.

Usage: redraw-areas-check.py NSMONKEY [FIRST_SEED LAST_SEED [STEPS]]
"""
import os
import queue
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BINARY = os.path.abspath(sys.argv[1])
FIRST, LAST = (int(sys.argv[2]), int(sys.argv[3])) if len(sys.argv) > 3 \
    else (1010, 1021)
STEPS = int(sys.argv[4]) if len(sys.argv) > 4 else 20
AREA = re.compile(r'INVALIDATE_AREA WIN \d+ (?:ALL|X (-?\d+) Y (-?\d+) '
                  r'WIDTH (-?\d+) HEIGHT (-?\d+))')
# how far a colour may be off: a blend drawn in pieces rounds differently
NEAR = 12


class Browser:
    def __init__(self, seed, home):
        self.ppm = os.path.join(home, 'window.ppm')
        env = dict(os.environ, VITASURF_PLOT_PAINT=self.ppm,
                   VITASURF_WIN_SIZE='700x480', VITASURF_EXEC_ANY='1',
                   HOME=home, VITASURF_ROOT=ROOT,
                   VITASURF_MONKEY_FONT=ROOT + '/resources/fonts')
        self.p = subprocess.Popen([BINARY, '--enable_javascript=1'],
                                  cwd=ROOT + '/deps/netsurf', env=env,
                                  stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT)
        self.lines = queue.Queue()
        self.asked = []
        self.what = ''
        threading.Thread(target=self.read, daemon=True).start()
        self.say('WINDOW NEW file://%s/redraw-areas.html?%d' % (HERE, seed))

    def read(self):
        for line in self.p.stdout:
            if not line.startswith((b'PLOT', b'GENERIC POLL')):
                self.lines.put(line.decode('utf8', 'replace').rstrip())
        self.lines.put(None)

    def say(self, command):
        self.p.stdin.write((command + '\n').encode())
        self.p.stdin.flush()

    def until(self, pattern, seconds=20):
        end = time.time() + seconds
        while True:
            try:
                line = self.lines.get(timeout=max(.05, end - time.time()))
            except queue.Empty:
                return False
            if line is None:
                return False
            m = AREA.search(line)
            if m:
                self.asked.append(None if m[1] is None else
                                  tuple(int(v) for v in m.groups()))
            m = re.search(r'console.*STEP (\d+ .*)', line)
            if m:
                self.what = m[1]
            if re.search(pattern, line):
                return True

    def picture(self):
        self.say('WINDOW REDRAW 0')
        if not self.until('REDRAW WIN 0 STOP'):
            return None
        with open(self.ppm, 'rb') as f:
            data = f.read()
        at = data.index(b'255\n') + 4
        w, h = map(int, data[3:at - 5].split())
        return w, h, bytearray(data[at:])


def drawn(asked, w, h, screen, now):
    """Copy the areas asked for to the screen: how many pixels they are."""
    rows = [[] for _ in range(h)]
    for r in asked:
        x0, y0, x1, y1 = (0, 0, w, h) if r is None else (
            max(0, r[0]), max(0, r[1]),
            min(w, r[0] + r[2]), min(h, r[1] + r[3]))
        if x1 <= x0:
            continue
        for y in range(y0, y1):
            a, b = (y * w + x0) * 3, (y * w + x1) * 3
            screen[a:b] = now[a:b]
            rows[y].append((x0, x1))
    pixels = 0
    for row in rows:
        end = 0
        for a, b in sorted(row):
            if b > end:
                pixels += b - max(a, end)
                end = b
    return pixels


def stale(w, h, screen, now):
    """The box round what still differs, or None."""
    xs, ys = [], []
    for y in range(h):
        a, b = screen[y * w * 3:(y + 1) * w * 3], now[y * w * 3:(y + 1) * w * 3]
        if a == b:
            continue
        bad = [i // 3 for i in range(w * 3) if abs(a[i] - b[i]) > NEAR]
        if bad:
            xs += [bad[0], bad[-1]]
            ys.append(y)
    return (min(xs), ys[0], max(xs) + 1, ys[-1] + 1) if xs else None


def run(seed):
    home = tempfile.mkdtemp(prefix='redraw-areas-')
    wrong, pixels, steps = [], 0, 0
    b = Browser(seed, home)
    try:
        if not b.until('console.*QUIET 0', 30):
            return ['seed %d: did not load' % seed], 0, 0
        shown = b.picture()
        b.asked.clear()
        for i in range(1, STEPS + 1):
            b.say('WINDOW EXEC WIN 0 /*vs-exec*/step(%d)' % i)
            if not b.until('console.*QUIET %d$' % i):
                wrong.append('seed %d: step %d did not finish' % (seed, i))
                break
            now = b.picture()
            if now is None or shown is None:
                wrong.append('seed %d: step %d not drawn' % (seed, i))
                break
            if now[:2] == shown[:2]:
                w, h = now[:2]
                pixels += drawn(b.asked, w, h, shown[2], now[2]) / (w * h)
                steps += 1
                left = stale(w, h, shown[2], now[2])
                if left:
                    wrong.append('seed %d step %s: stale %s, asked for %s' %
                                 (seed, b.what, left, b.asked[:6]))
            shown = now
            b.asked.clear()
        b.say('QUIT')
    except OSError as e:
        wrong.append('seed %d: %s' % (seed, e))
    finally:
        try:
            b.p.wait(5)
        except subprocess.TimeoutExpired:
            b.p.kill()
            b.p.wait()
        shutil.rmtree(home, ignore_errors=True)
    return wrong, pixels, steps


def main():
    wrong, pixels, steps = [], 0, 0
    with ThreadPoolExecutor(4) as pool:
        for w, p, n in pool.map(run, range(FIRST, LAST + 1)):
            wrong += w
            pixels += p
            steps += n
    for line in wrong:
        print('FAIL ' + line)
    if not wrong:
        print('PASS nothing stale after %d steps' % steps)
    share = 100 * pixels / max(steps, 1)
    ok = steps and share < 70
    print('%s %d%% of the window drawn again after a step (under 70 wanted)' %
          ('PASS' if ok else 'FAIL', share))
    return 1 if wrong or not ok else 0


sys.exit(main())
