#!/usr/bin/env python3
"""What libsvgtiny and the framebuffer's painter draw of tests/images/
svg-features.html, against Chrome's colours at points of each drawing
(svg-features.txt: a drawing's name, then x,y:colour where the 5 by 5
pixels about the point are all but one colour).

    tests/images/svg-features-test.py path/to/nsmonkey
"""
import os
import subprocess
import sys
import tempfile

here = os.path.dirname(os.path.abspath(__file__))
binary = os.path.abspath(sys.argv[1])
out = os.path.join(tempfile.mkdtemp(), 'page.ppm')
env = dict(os.environ, VITASURF_PLOT_PAINT=out, VITASURF_WIN_SIZE='960x480')
subprocess.run(['sh', '-c', '{ echo "WINDOW NEW file://%s/svg-features.html"; '
                'sleep 4; echo "WINDOW REDRAW 0"; sleep 1; echo QUIT; } | '
                'timeout 40 "%s" --enable_javascript=1' % (here, binary)],
               cwd=os.path.join(here, '../../deps/netsurf'), env=env,
               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
data = open(out, 'rb').read()
head, _, pixels = data.partition(b'\n')
width = int(head.split()[1])
fails = 0
for i, line in enumerate(open(os.path.join(here, 'svg-features.txt'))):
    name, *points = line.split()
    bad = []
    for point in points:
        at, want = point.split(':')
        x, y = (int(v) for v in at.split(','))
        o = ((i // 10 * 96 + 4 + y) * width + i % 10 * 96 + 4 + x) * 3
        got = pixels[o:o + 3]
        if max(abs(a - b) for a, b in zip(got, bytes.fromhex(want))) > 32:
            bad.append('%s is %s, not %s' % (at, got.hex(), want))
    if bad:
        fails += 1
    print('%s %s (%d points)%s' % ('FAIL' if bad else 'PASS', name,
                                   len(points), ': ' + '; '.join(bad[:4])
                                   if bad else ''))
print('%d of %d failed' % (fails, i + 1))
sys.exit(1 if fails else 0)
