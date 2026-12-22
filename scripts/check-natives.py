#!/usr/bin/env python3
"""Fail when the prelude assigns NV.__vitaX over a native C makes.

The prelude's NV.__vitaSlots = ... replaced the binding of that name, which
tells layout what each <slot> holds, and every page of web components was
drawn without its content for two days (reddit.com was blank).
"""
import glob, os, re, sys
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def names(pattern, rx):
    r = {}
    for p in sorted(glob.glob(os.path.join(R, pattern))):
        for m in re.finditer(rx, open(p, encoding='utf-8', errors='replace').read()):
            r.setdefault(m.group(1), os.path.relpath(p, R))
    return r
c = names('vita/js/*.c', r'JS_(?:SetPropertyStr|DefinePropertyValueStr)\(\s*ctx,\s*\w+,\s*"(__vita\w+)"')
js = names('vita/js/*.js', r'NV\.(__vita\w+)\s*=(?!=)')
bad = sorted(set(c) & set(js))
for n in bad:
    print('%s: made in %s and assigned in %s' % (n, c[n], js[n]))
print('%d natives, %d assigned by script, %d in both' % (len(c), len(js), len(bad)))
sys.exit(1 if bad or len(c) < 50 else 0)
