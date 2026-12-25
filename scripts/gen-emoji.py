#!/usr/bin/env python3
"""Pack Noto Color Emoji's pictures into resources/emoji.pak (VitaSurf).

    scripts/gen-emoji.py NotoColorEmoji.ttf [resources/emoji.pak]

Needs fontTools and Pillow. The font (SIL Open Font License 1.1) is 10 MB of
136x128 PNGs, which FreeType on the console would read and scale for each
size; the pack has each picture once, SIZE pixels square, as WebP.

The pack, little endian:

    "VEMO"  u16 version (1)  u16 SIZE  u32 entries  u32 code points
    entries, by first code point and then the longest first:
        u32 first  u32 where its others start  u32 where its picture starts
        u16 how many others  u16 the picture's bytes
    the other code points, u32 each
    the pictures, their places counted from here

U+FE0F is left out of the sequences: whoever looks one up passes over it.
"""
import io
import struct
import sys

from fontTools.ttLib import TTFont
from PIL import Image

SIZE = 40
QUALITY = 72


def sequences(font):
    """every sequence of code points the font has a glyph for"""
    names = {}
    for cp, name in font.getBestCmap().items():
        names.setdefault(name, []).append((cp,))
    found = {}
    for name, seqs in names.items():
        for s in seqs:
            found[s] = name
    single = {n: s[0][0] for n, s in names.items()}
    for lookup in font['GSUB'].table.LookupList.Lookup:
        for sub in lookup.SubTable:
            if hasattr(sub, 'ExtSubTable'):
                sub = sub.ExtSubTable
            if not hasattr(sub, 'ligatures'):
                continue
            for first, ligs in sub.ligatures.items():
                for lig in ligs:
                    parts = [first] + lig.Component
                    if all(p in single for p in parts):
                        found[tuple(single[p] for p in parts)] = lig.LigGlyph
    return found


def main():
    font = TTFont(sys.argv[1])
    out = sys.argv[2] if len(sys.argv) > 2 else 'resources/emoji.pak'
    pictures = {}
    for strike in font['CBDT'].strikeData:
        pictures.update(strike)
    entries, blobs, places = {}, bytearray(), {}
    every = sequences(font)
    for seq, name in every.items():
        # two people each with a skin tone take a quarter of the pictures, for
        # every pair of tones there is: they have the one of neither
        tones = [c for c in seq if 0x1f3fb <= c <= 0x1f3ff]
        if len(tones) > 1:
            name = every.get(tuple(c for c in seq if c not in tones), name)
        glyph = pictures.get(name)
        plain = tuple(c for c in seq if c != 0xfe0f)
        # digits, * and # are text by themselves, and so is what has no picture
        if glyph is None or not plain or (len(plain) == 1 and plain[0] < 0xa9):
            continue
        if plain[0] < 0x80 and plain[-1] != 0x20e3:
            continue
        if name not in places:
            im = Image.open(io.BytesIO(glyph.imageData)).convert('RGBA')
            side = max(im.size)
            square = Image.new('RGBA', (side, side))
            square.paste(im, ((side - im.width) // 2, (side - im.height) // 2))
            b = io.BytesIO()
            square.resize((SIZE, SIZE), Image.LANCZOS).save(
                b, 'WEBP', quality=QUALITY, method=6, alpha_quality=80)
            places[name] = (len(blobs), b.tell())
            blobs += b.getvalue()
        entries[plain] = places[name]
    pool, table = [], bytearray()
    for seq in sorted(entries, key=lambda s: (s[0], -len(s), s)):
        at, size = entries[seq]
        table += struct.pack('<IIIHH', seq[0], len(pool), at, len(seq) - 1, size)
        pool += seq[1:]
    with open(out, 'wb') as f:
        f.write(b'VEMO' + struct.pack('<HHII', 1, SIZE, len(entries), len(pool)))
        f.write(table)
        f.write(struct.pack('<%dI' % len(pool), *pool))
        f.write(blobs)
    print('%s: %d sequences, %d pictures, %d KB of them, %d KB in all' % (
        out, len(entries), len(places), len(blobs) // 1024,
        (16 + len(table) + 4 * len(pool) + len(blobs)) // 1024))


main()
