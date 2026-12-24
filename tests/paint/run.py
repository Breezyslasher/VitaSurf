#!/usr/bin/env python3
"""What is painted at points of a page, in the harness.

  tests/paint/run.py [PAGE...]

Each page says in a comment which colour is on top where:

  <!-- paint: 50,50=#00ff00 300,300=#ff0000 -->

The harness prints what it is asked to plot (VITASURF_PLOT_STYLE); the
filled rectangles and polygons are replayed within their clips, and the last
one over each point is its colour. Text, images and curves are not replayed,
so a page keeps its points clear of them.

A page that says "painted:" in place of "paint:" is drawn with the painter the
framebuffer has (VITASURF_PLOT_PAINT), pictures, gradients and text with it,
and a colour may be 8 out in each of red, green and blue.
"""
import concurrent.futures
import glob
import os
import re
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
NETSURF = os.path.join(HERE, '../../deps/netsurf')
SECONDS = float(os.environ.get('SECS', '3'))


def plots(page, picture=None):
    env = dict(os.environ, VITASURF_PLOT_STYLE='1',
               VITASURF_WIN_SIZE='960x544', NO_PROXY='*')
    if picture:
        env['VITASURF_PLOT_PAINT'] = picture
        env['VITASURF_MONKEY_FONT'] = os.path.join(HERE,
                                                   '../../resources/fonts')
    p = subprocess.Popen([os.environ.get('NSMONKEY', './nsmonkey'), '--enable_javascript=1'], cwd=NETSURF,
                         env=env, stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    p.stdin.write(('WINDOW NEW file://%s\n' % page).encode())
    p.stdin.flush()
    time.sleep(SECONDS)
    p.stdin.write(b'WINDOW REDRAW 0\n')
    p.stdin.flush()
    time.sleep(0.7)
    out, _ = p.communicate(b'QUIT\n', timeout=30)
    out = out.decode('utf-8', 'replace')
    # the last whole redraw
    return out[out.rfind('START REDRAW'):] if 'START REDRAW' in out else out


def inside(x, y, pts):
    odd = False
    for i in range(len(pts)):
        (x0, y0), (x1, y1) = pts[i - 1], pts[i]
        if (y0 > y) != (y1 > y) and \
                x < x0 + (y - y0) * (x1 - x0) / (y1 - y0):
            odd = not odd
    return odd


def colours(text, points):
    got = {pt: None for pt in points}
    clip = (0, 0, 960, 544)
    fill = None
    shape = []
    for line in text.split('\n'):
        m = re.match(r'PLOT (CLIP|RECT) X0 (-?\d+) Y0 (-?\d+) X1 (-?\d+) Y1 (-?\d+)', line)
        if m:
            r = tuple(int(v) for v in m.groups()[1:])
            if m.group(1) == 'CLIP':
                clip = r
            elif fill is not None:
                for x, y in points:
                    if max(r[0], clip[0]) <= x < min(r[2], clip[2]) and \
                            max(r[1], clip[1]) <= y < min(r[3], clip[3]):
                        got[(x, y)] = fill
            continue
        if line.startswith('PLOT POINTS '):
            v = [int(n) for n in line.split()[2:]]
            shape = list(zip(v[::2], v[1::2]))
            continue
        if line.startswith('PLOT POLYGON'):
            for x, y in points:
                if fill is not None and clip[0] <= x < clip[2] and \
                        clip[1] <= y < clip[3] and \
                        inside(x + 0.5, y + 0.5, shape):
                    got[(x, y)] = fill
            continue
        m = re.match(r'PLOT STYLE FILL ([0-9a-f]{8}) FTYPE (\d)', line)
        if m:
            v = m.group(1)
            fill = '#' + v[6:8] + v[4:6] + v[2:4] if m.group(2) != '0' else None
    return got


def painted(page, points):
    with tempfile.TemporaryDirectory() as d:
        plots(page, d + '/page.ppm')
        data = open(d + '/page.ppm', 'rb').read()
    head, data = data.split(b'\n', 1)
    width = int(head.split()[1])
    return {(x, y): '#' + data[(y * width + x) * 3:][:3].hex()
            for x, y in points}


def near(a, b):
    return all(abs(int(a[i:i + 2], 16) - int(b[i:i + 2], 16)) <= 8
               for i in (1, 3, 5))


def check(page):
    """One page: whether it is wrong, and what to say of it."""
    page = os.path.abspath(page)
    m = re.search(r'<!-- paint(ed)?:\s(.*?)\s-->', open(page).read(), re.S)
    want = {}
    for w in m.group(2).split():
        at, colour = w.split('=')
        want[tuple(int(v) for v in at.split(','))] = colour
    if m.group(1):
        got = painted(page, want)
        got = {k: want[k] if near(got[k], want[k]) else got[k]
               for k in want}
    else:
        got = colours(plots(page), want)
    wrong = ['%d,%d is %s, not %s' % (k + (got[k], want[k]))
             for k in want if got[k] != want[k]]
    return bool(wrong), '%s: %s%s' % (
        'FAIL' if wrong else 'PASS', os.path.basename(page),
        ': ' + '; '.join(wrong) if wrong else '')


def main(pages):
    """A page mostly waits, so a few are drawn at once (JOBS); one that is
    wrong is drawn again by itself, as a busy machine is late."""
    bad = 0
    pages = pages or sorted(glob.glob(HERE + '/*.html'))
    jobs = int(os.environ.get('JOBS', 2 * (os.cpu_count() or 1)))
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        results = list(pool.map(check, pages))
    for page, (wrong, line) in zip(pages, results):
        if wrong:
            wrong, line = check(page)
        bad += wrong
        print(line)
    return 1 if bad else 0


sys.exit(main(sys.argv[1:]))
