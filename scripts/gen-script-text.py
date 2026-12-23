#!/usr/bin/env python3
"""Make the fonts and the word list for text that needs shaping (VitaSurf).

    scripts/gen-script-text.py NOTO_DIR ICU_DICTIONARIES_DIR [resources]

NOTO_DIR is searched for the Regular face of Noto Sans for each script below
(SIL Open Font License 1.1; Debian's fonts-noto-core has them), which is
written to resources/fonts without its hinting. ICU_DICTIONARIES_DIR is
icu4c/source/data/brkitr/dictionaries of ICU (Unicode License), whose word
lists say where Thai, Lao, Burmese and Khmer, written without spaces, may be
broken into lines; they go into resources/breaks.pak.

The pack, little endian:

    "VWBR"  u32 version (1)  u32 lists
    lists: u32 first code point  u32 its first edge, from the edges' start
           u32 how many edges
    edges, u32 each:
        bits 0-6   the character, from the list's first code point
        bit  7     the last edge of its node
        bit  8     a word may end here
        bits 9-31  the node it leads to, as its first edge, or 0

A list is the smallest automaton of its words, which start at its edge 1.
Needs fontTools.
"""
import os
import re
import struct
import sys

from fontTools import subset

FONTS = ['Devanagari', 'Bengali', 'Gurmukhi', 'Gujarati', 'Oriya', 'Tamil',
         'Telugu', 'Kannada', 'Malayalam', 'Sinhala', 'Thai', 'Lao',
         'Myanmar', 'Khmer']
LISTS = [('thaidict.txt', 0x0e00), ('laodict.txt', 0x0e80),
         ('burmesedict.txt', 0x1000), ('khmerdict.txt', 0x1780)]


def find(root, name):
    for at, _, files in os.walk(root):
        if name in files:
            return os.path.join(at, name)
    sys.exit('no %s under %s' % (name, root))


def font(src, dst):
    o = subset.Options()
    o.layout_features = ['*']
    o.hinting = False
    o.desubroutinize = True
    o.notdef_outline = True
    o.name_IDs = [0, 1, 2, 3, 4, 5, 6, 13, 14]
    o.drop_tables += ['DSIG', 'GDSC', 'meta']
    f = subset.load_font(src, o)
    s = subset.Subsetter(o)
    s.populate(unicodes=f.getBestCmap().keys())
    s.subset(f)
    subset.save_font(f, dst, o)


class Node:
    __slots__ = ('edges', 'final', 'at')

    def __init__(self):
        self.edges = {}
        self.final = False
        self.at = 0

    def key(self):
        return self.final, tuple((c, id(n)) for c, n in self.edges.items())


def automaton(words):
    """The smallest acyclic automaton of sorted words (Daciuk et al.)."""
    root, seen, open_, prev = Node(), {}, [], ''

    def close(depth):
        while len(open_) > depth:
            parent, c, n = open_.pop()
            parent.edges[c] = seen.setdefault(n.key(), n)
    for w in words:
        same = 0
        while same < min(len(w), len(prev)) and w[same] == prev[same]:
            same += 1
        close(same)
        n = open_[-1][2] if open_ else root
        for c in w[same:]:
            child = Node()
            n.edges[c] = child
            open_.append((n, c, child))
            n = child
        n.final = True
        prev = w
    close(0)
    return root


def word_list(path, base):
    words = set()
    for line in open(path, encoding='utf-8-sig'):
        w = re.split(r'[\t ]', line.split('#')[0].strip())[0]
        if len(w) > 1 and all(base <= ord(c) < base + 128 for c in w):
            words.add(w)
    root = automaton(sorted(words))
    order, at, todo, done = [], 1, [root], set()
    while todo:
        n = todo.pop()
        if id(n) in done or not n.edges:
            continue
        done.add(id(n))
        n.at = at
        at += len(n.edges)
        order.append(n)
        todo += n.edges.values()
    edges = [0]
    for n in order:
        for i, (c, to) in enumerate(sorted(n.edges.items())):
            edges.append((ord(c) - base) | (i == len(n.edges) - 1) << 7 |
                         to.final << 8 | to.at << 9)
    print('%s: %d words, %d edges' % (os.path.basename(path), len(words),
                                      len(edges)))
    return edges


def main(noto, icu, out='resources'):
    for name in FONTS:
        dst = os.path.join(out, 'fonts', 'NotoSans%s.ttf' % name)
        font(find(noto, 'NotoSans%s-Regular.ttf' % name), dst)
        print(dst, os.path.getsize(dst))
    lists, edges = [], []
    for name, base in LISTS:
        e = word_list(find(icu, name), base)
        lists.append((base, len(edges), len(e)))
        edges += e
    with open(os.path.join(out, 'breaks.pak'), 'wb') as f:
        f.write(b'VWBR' + struct.pack('<II', 1, len(lists)))
        for x in lists:
            f.write(struct.pack('<III', *x))
        f.write(struct.pack('<%dI' % len(edges), *edges))


if len(sys.argv) not in (3, 4):
    sys.exit(__doc__)
main(*sys.argv[1:])
