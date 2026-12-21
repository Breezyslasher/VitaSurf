#!/usr/bin/env python3
r"""Encrypt a fragmented MP4 with Common Encryption, for the Clear Key tests.

    python3 -I tests/media/cenc-pack.py IN OUT SCHEME KID KEY [nopssh]

IN is a fragmented MP4 as ffmpeg writes one (an empty moov, then a moof
and mdat a fragment); SCHEME is cenc (AES-CTR, a random 8-byte IV a
sample) or cbcs (AES-CBC from a constant IV, the 1:9 pattern for video
and every block for audio); KID and KEY are 32 hex digits. Each sample
entry becomes encv or enca with a sinf (frma, schm, tenc), each traf gets
a senc with its samples' IVs and, for H.264, subsamples that leave the
length prefixes, NAL headers and non-slice NAL units clear, with saiz
and saio pointing at it, and the moov a pssh of the common system ID
(1077efec-c0b2-4d02-ace3-3c1e52e2fb4b, version 1, the key ID), which
Clear Key reads its key IDs from; nopssh leaves it out.

ISO/IEC 23001-7 is the format; Shaka Packager and Bento4 write the same.
"""
import os
import struct
import sys



# --- AES-128 encryption, FIPS-197, written out so the packager needs no
# --- module beyond Python's own

def _xt(a):
    return ((a << 1) ^ 0x1b) & 0xff if a & 0x80 else a << 1


def _sbox():
    sb = [0] * 256
    p = q = 1
    while True:
        p = p ^ ((p << 1) & 0xff) ^ (0x1b if p & 0x80 else 0)
        q ^= q << 1
        q ^= q << 2
        q ^= q << 4
        q &= 0xff
        if q & 0x80:
            q ^= 0x09
        x = q ^ ((q << 1) | (q >> 7)) & 0xff ^ ((q << 2) | (q >> 6)) & 0xff \
            ^ ((q << 3) | (q >> 5)) & 0xff ^ ((q << 4) | (q >> 4)) & 0xff
        sb[p] = (x ^ 0x63) & 0xff
        if p == 1:
            break
    sb[0] = 0x63
    return sb


SBOX = _sbox()


class AES128:
    def __init__(self, key):
        w = [list(key[i:i + 4]) for i in range(0, 16, 4)]
        rc = 1
        for i in range(4, 44):
            t = list(w[i - 1])
            if i % 4 == 0:
                t = [SBOX[t[1]] ^ rc, SBOX[t[2]], SBOX[t[3]], SBOX[t[0]]]
                rc = _xt(rc)
            w.append([w[i - 4][j] ^ t[j] for j in range(4)])
        self.rk = [sum(w[r * 4:r * 4 + 4], []) for r in range(11)]

    def encrypt(self, block):
        s = [block[i] ^ self.rk[0][i] for i in range(16)]
        for r in range(1, 11):
            s = [SBOX[x] for x in s]
            s = [s[(i + 4 * (i % 4)) % 16] for i in range(16)]
            if r != 10:
                m = []
                for c in range(4):
                    a = s[4 * c:4 * c + 4]
                    t = a[0] ^ a[1] ^ a[2] ^ a[3]
                    m += [a[i] ^ t ^ _xt(a[i] ^ a[(i + 1) % 4]) for i in range(4)]
                s = m
            s = [s[i] ^ self.rk[r][i] for i in range(16)]
        return bytes(s)

COMMON_SYSTEM = bytes.fromhex('1077efecc0b24d02ace33c1e52e2fb4b')
CONTAINERS = {b'moov', b'trak', b'mdia', b'minf', b'stbl', b'moof',
              b'traf', b'mvex', b'edts', b'dinf'}


def parse(data, start=0, end=None):
    """The boxes in data[start:end]: [type, payload or children]."""
    out = []
    end = len(data) if end is None else end
    i = start
    while i + 8 <= end:
        size, typ = struct.unpack('>I4s', data[i:i + 8])
        hl = 8
        if size == 1:
            size = struct.unpack('>Q', data[i + 8:i + 16])[0]
            hl = 16
        elif size == 0:
            size = end - i
        if typ in CONTAINERS:
            out.append([typ, parse(data, i + hl, i + size), i])
        else:
            out.append([typ, bytes(data[i + hl:i + size]), i])
        i += size
    return out


def box(typ, payload):
    return struct.pack('>I4s', 8 + len(payload), typ) + payload


def build(boxes):
    out = b''
    for b in boxes:
        typ, body = b[0], b[1]
        out += box(typ, build(body) if isinstance(body, list) else body)
    return out


def find(boxes, typ):
    return [b for b in boxes if b[0] == typ]


def full(version, flags, rest):
    return struct.pack('>I', (version << 24) | flags) + rest


class Track:
    pass


def protect_moov(moov, scheme, kid, const_iv, pssh):
    tracks = {}
    for trak in find(moov, b'trak'):
        tkhd = find(trak[1], b'tkhd')[0][1]
        tid = struct.unpack('>I', tkhd[12:16] if tkhd[0] == 0 else tkhd[20:24])[0]
        mdia = find(trak[1], b'mdia')[0][1]
        hdlr = find(mdia, b'hdlr')[0][1][8:12]
        stbl = find(find(mdia, b'minf')[0][1], b'stbl')[0][1]
        for b in stbl:
            if b[0] != b'stsd':
                continue
            p = b[1]
            entry = p[8:]
            size, fmt = struct.unpack('>I4s', entry[:8])
            body = entry[8:size]
            video = hdlr == b'vide'
            crypt, skip = (1, 9) if video else (0, 0)
            if scheme == b'cenc':
                tenc = full(0, 0, b'\0\0' + b'\1' + b'\x08' + kid)
            else:
                tenc = full(1, 0, b'\0' + bytes([(crypt << 4) | skip]) +
                            b'\1' + b'\0' + kid + b'\x10' + const_iv)
            sinf = box(b'sinf', box(b'frma', fmt) +
                       box(b'schm', full(0, 0, scheme + struct.pack('>I', 0x10000))) +
                       box(b'schi', box(b'tenc', tenc)))
            new_fmt = b'encv' if video else b'enca'
            b[1] = p[:8] + box(new_fmt, body + sinf) + entry[size:]
            t = Track()
            t.video = video
            t.codec = fmt
            t.crypt, t.skip = crypt, skip
            tracks[tid] = t
    if pssh:
        moov.append([b'pssh', full(1, 0, COMMON_SYSTEM + struct.pack('>I', 1) +
                                   kid + struct.pack('>I', 0)), 0])
    return tracks


def nal_subsamples(sample, scheme):
    """Clear and encrypted runs over an AVCC sample: slice NAL units have
    their prefix and header clear and the rest, in whole blocks,
    encrypted; anything else is clear."""
    subs = []
    clear = 0
    i = 0
    while i + 4 <= len(sample):
        n = struct.unpack('>I', sample[i:i + 4])[0]
        nal_type = sample[i + 4] & 0x1f if n > 0 else 0
        whole = 4 + n
        if nal_type in (1, 5) and n > 1 + 16:
            enc = (n - 1) // 16 * 16
            clear += whole - enc
            while clear > 0xffff:
                subs.append((0xffff, 0))
                clear -= 0xffff
            subs.append((clear, enc))
            clear = 0
        else:
            clear += whole
        i += whole
    if clear:
        while clear > 0xffff:
            subs.append((0xffff, 0))
            clear -= 0xffff
        subs.append((clear, 0))
    return subs


def ctr(key, iv16, data):
    aes = AES128(key)
    c = int.from_bytes(iv16, 'big')
    out = bytearray()
    for i in range(0, len(data), 16):
        ks = aes.encrypt(c.to_bytes(16, 'big'))
        c = (c + 1) & ((1 << 128) - 1)
        out += bytes(x ^ y for x, y in zip(data[i:i + 16], ks))
    return bytes(out)


def cbc_blocks(key, iv, data):
    aes = AES128(key)
    out = bytearray()
    prev = iv
    for i in range(0, len(data), 16):
        prev = aes.encrypt(bytes(x ^ y for x, y in zip(data[i:i + 16], prev)))
        out += prev
    return bytes(out)


def encrypt_sample(sample, t, scheme, key, iv, subs):
    s = bytearray(sample)
    runs = subs if subs else [(0, len(s))]
    if scheme == b'cenc':
        # one keystream over the encrypted runs of the sample
        at = 0
        enc_bytes = bytearray()
        spans = []
        for c, e in runs:
            at += c
            spans.append((at, e))
            enc_bytes += s[at:at + e]
            at += e
        out = ctr(key, iv + b'\0' * 8, bytes(enc_bytes))
        k = 0
        for at, e in spans:
            s[at:at + e] = out[k:k + e]
            k += e
        return bytes(s)
    crypt, skip = (t.crypt, t.skip) if (t.crypt or t.skip) else (1, 0)
    at = 0
    for c, e in runs:
        at += c
        p = at
        blocks = e // 16
        chain = iv
        while blocks > 0:
            n = min(crypt, blocks)
            if n:
                enc = cbc_blocks(key, chain, bytes(s[p:p + n * 16]))
                s[p:p + n * 16] = enc
                chain = enc[-16:]
                p += n * 16
                blocks -= n
            m = min(skip, blocks)
            p += m * 16
            blocks -= m
            if crypt == 0:
                break
        at += e
    return bytes(s)


def protect_fragment(moof, mdat, mdat_start, moof_start, data, tracks,
                     scheme, key, const_iv):
    plans = []
    for traf in find(moof, b'traf'):
        tfhd = find(traf[1], b'tfhd')[0][1]
        fl = struct.unpack('>I', tfhd[:4])[0] & 0xffffff
        tid = struct.unpack('>I', tfhd[4:8])[0]
        t = tracks[tid]
        pos = 8
        if fl & 1: pos += 8
        if fl & 2: pos += 4
        if fl & 8: pos += 4
        def_size = None
        if fl & 0x10:
            def_size = struct.unpack('>I', tfhd[pos:pos + 4])[0]
        entries = []
        for trun in find(traf[1], b'trun'):
            p = trun[1]
            tf = struct.unpack('>I', p[:4])[0] & 0xffffff
            n = struct.unpack('>I', p[4:8])[0]
            q = 8
            off = struct.unpack('>i', p[q:q + 4])[0] if tf & 1 else 0
            if tf & 1: q += 4
            if tf & 4: q += 4
            at = moof_start + off
            for _ in range(n):
                size = def_size
                if tf & 0x100: q += 4
                if tf & 0x200:
                    size = struct.unpack('>I', p[q:q + 4])[0]; q += 4
                if tf & 0x400: q += 4
                if tf & 0x800: q += 4
                sample = bytes(data[at:at + size])
                subs = nal_subsamples(sample, scheme) if t.video else []
                iv = os.urandom(8) if scheme == b'cenc' else const_iv
                data[at:at + size] = encrypt_sample(sample, t, scheme, key, iv, subs)
                entries.append((iv if scheme == b'cenc' else b'', subs))
                at += size
        flags = 2 if t.video else 0
        senc = struct.pack('>I', len(entries))
        sizes = []
        for iv, subs in entries:
            e = iv
            if flags & 2:
                e += struct.pack('>H', len(subs))
                for c, n in subs:
                    e += struct.pack('>HI', c, n)
            senc += e
            sizes.append(len(e))
        plans.append((traf, full(0, flags, senc), sizes))
    # lay the new boxes out: senc, saiz and saio go at each traf's end
    old_len = len(build([[b'moof', moof]]))
    for traf, senc, sizes in plans:
        default = sizes[0] if sizes and all(s == sizes[0] for s in sizes) else 0
        saiz = full(0, 0, bytes([default]) + struct.pack('>I', len(sizes)) +
                    (b'' if default else bytes(sizes)))
        traf[1].append([b'saiz', saiz, 0])
        traf[1].append([b'saio', full(0, 0, struct.pack('>II', 1, 0)), 0])
        traf[1].append([b'senc', senc, 0])
    new_len = len(build([[b'moof', moof]]))
    delta = new_len - old_len
    # the trun data offsets move with the moof's growth
    for traf in find(moof, b'traf'):
        for trun in find(traf[1], b'trun'):
            p = bytearray(trun[1])
            tf = struct.unpack('>I', p[:4])[0] & 0xffffff
            if tf & 1:
                off = struct.unpack('>i', p[8:12])[0]
                p[8:12] = struct.pack('>i', off + delta)
            trun[1] = bytes(p)
    # each saio points at its senc's first entry, from the moof's start
    ob = bytearray(build([[b'moof', moof]]))
    i = 8
    while i < len(ob):
        tl, tt = struct.unpack('>I4s', ob[i:i + 8])
        if tt == b'traf':
            j = i + 8
            saio_at = senc_at = None
            while j < i + tl:
                bl, bt = struct.unpack('>I4s', ob[j:j + 8])
                if bt == b'saio': saio_at = j
                if bt == b'senc': senc_at = j
                j += bl
            ob[saio_at + 16:saio_at + 20] = struct.pack('>I', senc_at + 16)
        i += tl
    return bytes(ob)


def main():
    src, dst, scheme, kid, key = sys.argv[1:6]
    pssh = not (len(sys.argv) > 6 and sys.argv[6] == 'nopssh')
    scheme = scheme.encode()
    kid, key = bytes.fromhex(kid), bytes.fromhex(key)
    const_iv = bytes.fromhex('0123456789abcdeffedcba9876543210')
    data = bytearray(open(src, 'rb').read())
    top = parse(data)
    out = b''
    tracks = None
    i = 0
    while i < len(top):
        b = top[i]
        if b[0] == b'moov':
            tracks = protect_moov(b[1], scheme, kid, const_iv, pssh)
            out += build([b])
        elif b[0] == b'moof' and i + 1 < len(top) and top[i + 1][0] == b'mdat':
            mdat = top[i + 1]
            moof_bytes = protect_fragment(b[1], mdat, mdat[2], b[2], data,
                                          tracks, scheme, key, const_iv)
            mdat_len = struct.unpack('>I', data[mdat[2]:mdat[2] + 4])[0]
            out += moof_bytes + bytes(data[mdat[2]:mdat[2] + mdat_len])
            i += 1
        else:
            out += build([b]) if isinstance(b[1], list) else box(b[0], b[1])
        i += 1
    open(dst, 'wb').write(out)


main()
