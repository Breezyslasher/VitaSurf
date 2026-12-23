"""Write prelude_js.h, the prelude and its units as C arrays, as CMakeLists.txt
does for the Vita. Usage: gen-prelude.py ROOT OUTDIR"""
import sys, re, os
root, out = sys.argv[1], sys.argv[2]
cm = open(os.path.join(root, 'CMakeLists.txt')).read()
units = {}
for name in ['PRELUDE', 'PRELUDE_INTL', 'PRELUDE_STREAMS', 'PRELUDE_IDB', 'PRELUDE_CACHE', 'PRELUDE_WASM', 'PRELUDE_WEBAUDIO', 'PRELUDE_EME', 'PRELUDE_XPATH', 'PRELUDE_CANVAS', 'PRELUDE_WORKLET']:
    m = re.search(r'set\(' + name + r'_PARTS\s+(.*?)\)', cm, re.S)
    units[name] = m.group(1).split()
h = '/* generated */\n'
for name, parts in units.items():
    data = b''
    for part in parts:
        data += open(os.path.join(root, part), 'rb').read() + b'\n'
        stem = os.path.splitext(os.path.basename(part))[0]
        if name == 'PRELUDE' and not stem.startswith('natives-'):
            data += ("NV.__vitaPartDone&&NV.__vitaPartDone('%s');\n" % stem).encode()
    h += 'static const unsigned char %s_js[] = {%s0x00};\n' % (name.lower(), ''.join('0x%02x,' % b for b in data))
os.makedirs(out, exist_ok=True)
open(os.path.join(out, 'prelude_js.h'), 'w').write(h)
