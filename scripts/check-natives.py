#!/usr/bin/env python3
"""Fail when the prelude assigns NV.__vitaX over a native C makes, or has two
functions or variables of one name in its one scope, where the later silently
takes the earlier's place: a selector's selEnd took the text boxes' caret with
it, and a worker's tellWindow had every page a finger had touched ask before it
was left.

The prelude's NV.__vitaSlots = ... replaced the binding of that name, which
tells layout what each <slot> holds, and every page of web components was
drawn without its content for two days (reddit.com was blank).

And when it makes one of the browser's interfaces by its name on the window,
or says REAL.X for one interfaces.js does not keep.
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
# the browser's own interfaces, which a page may have replaced on its window:
# REAL.X, listed in interfaces.js, never new W.X
own = open(os.path.join(R, 'vita/js/interfaces.js'), encoding='utf-8').read()
own = own[own.index('var OWNED=('):]
own = set(re.findall(r'[A-Z]\w+', own[len('var OWNED=('):own.index('.split(')]))
wrong = 0
# a unit is a function of its own, without the prelude's names for them
# (the language's own names it does have)
LANG = set('''Object Function Array Number String Boolean Symbol Date RegExp
    Error EvalError RangeError ReferenceError SyntaxError TypeError URIError
    AggregateError Promise Proxy Map Set WeakMap WeakSet WeakRef DataView
    FinalizationRegistry ArrayBuffer Int8Array Uint8Array Uint8ClampedArray
    Int16Array Uint16Array Int32Array Uint32Array Float16Array Float32Array
    Float64Array BigInt64Array BigUint64Array'''.split())
PRELUDE = ('natives-open', 'prelude', 'nodes', 'natives-close')
for p in sorted(glob.glob(os.path.join(R, 'vita/js/*.js'))):
    if os.path.basename(p)[:-3] in PRELUDE:
        continue
    text = open(p, encoding='utf-8').read()
    for i, line in enumerate(text.split('\n'), 1):
        for n in re.findall(r'(?<![.\w])new ([A-Z]\w+)\(', re.sub(r'"[^"]*"|\'[^\']*\'', '', line)):
            if n in own - LANG and not re.search(r'(?:class|function) %s\b|(?<![.\w])%s\s*=(?!=)' % (n, n), text):
                print('%s:%d: new %s is whatever the page put there: say REAL.%s'
                      % (os.path.relpath(p, R), i, n, n))
                wrong += 1
for p in sorted(glob.glob(os.path.join(R, 'vita/js/*.js'))):
    for i, line in enumerate(open(p, encoding='utf-8'), 1):
        for n in re.findall(r'\bREAL\.([A-Z]\w+)', line):
            if n not in own and n != 'X':
                print('%s:%d: REAL.%s is not in interfaces.js\'s OWNED' % (
                    os.path.relpath(p, R), i, n))
                wrong += 1
        if re.search(r'(^|[^.\w])Object\((?!s\b)', line) and 'natives-open' not in p and 'worklet' not in p:
            print('%s:%d: Object is not a function here: toObj(x)' % (
                os.path.relpath(p, R), i))
            wrong += 1
        for n in re.findall(r'\bnew W\.([A-Z]\w+)', line):
            print('%s:%d: new W.%s is whatever the page put there: say REAL.%s'
                  % (os.path.relpath(p, R), i, n, n))
            wrong += 1
twice = 0
for p in sorted(glob.glob(os.path.join(R, 'vita/js/*.js'))):
    seen = {}
    for i, line in enumerate(open(p, encoding='utf-8'), 1):
        m = re.match(r'(?:function|var|let|const|class) (\w+)', line)
        if m and m.group(1) in seen:
            print('%s:%d: %s is on line %d too' % (
                os.path.relpath(p, R), i, m.group(1), seen[m.group(1)]))
            twice += 1
        elif m:
            seen[m.group(1)] = i
sys.exit(1 if bad or twice or wrong or len(c) < 50 else 0)
