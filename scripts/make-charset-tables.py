#!/usr/bin/env python3
"""Generates the tables of libparserutils' legacy encodings.

usage: make-charset-tables.py INDEX_DIR ALIASES OUT.h

INDEX_DIR holds the Encoding Standard's index-*.txt files and its
encodings.json, all from https://encoding.spec.whatwg.org/. The first run's
output is deps/libparserutils/src/charset/codecs/legacy_tables.h, and ALIASES,
deps/libparserutils/build/Aliases, is rewritten so that every label of the
standard names the encoding the standard gives it. Both are recorded as a
patch, so this is only needed when the standard changes.
"""
import json
import re
import sys

SINGLE = ['ibm866', 'koi8-r', 'koi8-u', 'macintosh', 'windows-874',
          'x-mac-cyrillic']
MULTI = [('jis0208', 11104), ('jis0212', 8836), ('euc-kr', 23750),
         ('gb18030', 23940), ('big5', 19782)]
# not in Aliases under the name, or with the number, IANA gives
NEW = {'x-user-defined': 4100}
# labels whose encoding NetSurf handles by itself, with its byte order mark
KEEP = {'UTF-16LE', 'replacement'}
RENAME = {'CP874': 'windows-874', 'MACCYRILLIC': 'x-mac-cyrillic',
          'CP949': None}


def index(folder, name, size):
    table = [0] * size
    for line in open('%s/index-%s.txt' % (folder, name)):
        if line.strip() and line[0] != '#':
            pointer, code = line.split()[:2]
            table[int(pointer)] = int(code, 16)
    return table


def cname(name):
    return name.replace('-', '_')


def rows(values, fmt, n):
    return ''.join('\t' + ' '.join(fmt % v for v in values[i:i + n]) + '\n'
                   for i in range(0, len(values), n))


def tables(folder, out):
    f = open(out, 'w')
    f.write('/*\n * Legacy encodings, from the Encoding Standard\'s indexes.\n'
            ' * Written by VitaSurf\'s scripts/make-charset-tables.py: do not'
            ' edit.\n *\n * 0 is a pointer or byte with no character. Of Big5,'
            ' bit n % 8 of\n * big5_plane2[n / 8] says pointer n is in plane 2'
            ' (U+2xxxx).\n */\n\n')
    for name in SINGLE:
        f.write('static const uint16_t %s_high[128] = {\n%s};\n\n' %
                (cname(name), rows(index(folder, name, 128), '0x%04X,', 8)))
    for name, size in MULTI:
        table = index(folder, name, size)
        f.write('static const uint16_t %s_index[%d] = {\n%s};\n\n' %
                (cname(name), size,
                 rows([v & 0xffff for v in table], '%d,', 12)))
        high = [i for i, v in enumerate(table) if v > 0xffff]
        assert not high or name == 'big5'
        if high:
            assert all(table[i] >> 16 == 2 for i in high)
            bits = [0] * ((size + 7) // 8)
            for i in high:
                bits[i // 8] |= 1 << (i % 8)
            f.write('static const uint8_t big5_plane2[%d] = {\n%s};\n\n' %
                    (len(bits), rows(bits, '%d,', 16)))
    ranges = []
    for line in open(folder + '/index-gb18030-ranges.txt'):
        if line.strip() and line[0] != '#':
            pointer, code = line.split()[:2]
            ranges.append((int(pointer), int(code, 16)))
    assert ranges[-1] == (189000, 0x10000)
    f.write('/* pointer and code point where each run starts; what is above'
            '\n * them, plane 1 and up, starts at pointer 189000 */\n'
            'static const uint16_t gb18030_ranges[%d][2] = {\n%s};\n' %
            (len(ranges) - 1,
             rows(['{ %d, 0x%04X },' % r for r in ranges[:-1]], '%s', 3)))
    f.close()


def key(label):
    return re.sub('[^a-z0-9]', '', label.lower())


def aliases(folder, path):
    lines = open(path).read().split('\n')
    owner, names, utf16 = {}, {}, []
    for group in json.load(open(folder + '/encodings.json')):
        for e in group['encodings']:
            if e['name'] == 'UTF-16LE':
                utf16 = [key(label) for label in e['labels']]
            if e['name'] in KEEP:
                continue
            names[key(e['name'])] = e['name']
            for label in e['labels']:
                owner[key(label)] = e['name']
    out, seen = [], set()
    for line in lines:
        if not line.strip() or line[0] == '#':
            out.append(line)
            continue
        head = re.match(r'(\S+)(\s+)(\d+)\s*(.*)$', line)
        canon, gap, mib, rest = head.groups()
        canon = RENAME.get(canon, canon)
        if canon is None:
            continue
        mine = names.get(key(canon))
        if owner.get(key(canon), mine) != mine:
            # its name is a label of another of the standard's encodings;
            # what other names it had go with it
            for a in rest.split():
                owner.setdefault(key(a), owner[key(canon)])
            continue
        keep = [a for a in rest.split() if owner.get(key(a), mine) == mine]
        if mine:
            canon = mine
            seen.add(mine)
        out.append([canon, gap, mib, keep] if mine else
                   (canon + gap + mib + '\t\t' + ' '.join(keep)).rstrip())
    for name, mib in NEW.items():
        if name not in seen:
            out.insert(-1, [name, '\t\t', str(mib), []])
            seen.add(name)
    # its labels that nothing has yet
    have = {key(a) for line in out if line[:1] != '#' for a in
            (line.split() if isinstance(line, str) else [line[0]] + line[3])}
    for i, line in enumerate(out):
        if isinstance(line, str) and re.match(r'UTF-16\s', line):
            more = ' '.join(a for a in utf16 if a not in have)
            if more:
                out[i] = line + ('\t\t' if len(line.split()) == 2 else ' ')
                out[i] += more
    missing = set(names.values()) - seen
    assert not missing, missing
    text = []
    for line in out:
        if isinstance(line, str):
            text.append(line)
            continue
        canon, gap, mib, keep = line
        have = {key(canon)} | {key(a) for a in keep}
        for label, name in owner.items():
            if name == canon and label not in have:
                keep.append(label)
        text.append((canon + gap + mib + '\t\t' + ' '.join(keep)).rstrip())
    open(path, 'w').write('\n'.join(text))


if __name__ == '__main__':
    tables(sys.argv[1], sys.argv[3])
    aliases(sys.argv[1], sys.argv[2])
