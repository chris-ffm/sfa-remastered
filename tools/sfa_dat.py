#!/usr/bin/env python3
"""Unpacks the Interplay DAT containers of Starfleet Academy (data.dat, MUSIC.DAT, INSTALL.DAT): sfa_dat.py CONTAINER FOLDER

Layout: docs/file-formats.md
"""
import struct, sys, os

CHUNK = 16384

def lzss(src, size, ring=None, r=4078):
    ring = ring if ring is not None else bytearray(b' ' * 4096)
    out = bytearray()
    i = 0
    n = len(src)
    while len(out) < size and i < n:
        flags = src[i]; i += 1
        for bit in range(8):
            if len(out) >= size or i >= n:
                break
            if flags >> bit & 1:
                c = src[i]; i += 1
                out.append(c); ring[r] = c; r = (r + 1) & 4095
            else:
                b0 = src[i]; b1 = src[i + 1]; i += 2
                pos = b0 | (b1 & 0xF0) << 4
                ln = (b1 & 0x0F) + 3
                for k in range(ln):
                    c = ring[(pos + k) & 4095]
                    out.append(c); ring[r] = c; r = (r + 1) & 4095
    return bytes(out[:size])

def entries(d):
    nd, nf, _, _ = struct.unpack('>4I', d[:16])
    p = 16
    dirs = []
    for _ in range(nd):
        l = d[p]; dirs.append(d[p + 1:p + 1 + l].decode('latin1')); p += 1 + l
    res = []
    for dn in dirs:
        cnt, _, _, _ = struct.unpack('>4I', d[p:p + 16]); p += 16
        for _ in range(cnt):
            l = d[p]; nm = d[p + 1:p + 1 + l].decode('latin1')
            fl, off, size, packed = struct.unpack('>4I', d[p + 1 + l:p + 17 + l]); p += 17 + l
            res.append((dn, nm, fl, off, size, packed))
    return res

def read(d, e):
    _, _, _, off, size, packed = e
    raw = d[off:off + packed]
    if e[2] & 0x20:      # flag 0x20: uncompressed, packed=0
        return d[off:off + size]
    out = bytearray()
    p = 0
    while p < len(raw) and len(out) < size:
        ln = struct.unpack('>H', raw[p:p + 2])[0]
        if ln & 0x8000:   # uncompressed block
            n = ln & 0x7fff
            out += raw[p + 2:p + 2 + n]
            p += 2 + n
            continue
        out += lzss(raw[p + 2:p + 2 + ln], min(CHUNK, size - len(out)))
        p += 2 + ln
    return bytes(out)

if __name__ == '__main__':
    path, out = sys.argv[1], sys.argv[2]
    d = open(path, 'rb').read()
    es = entries(d)
    bad = 0
    for e in es:
        data = read(d, e)
        if len(data) != e[4]: bad += 1
        dst = os.path.join(out, e[0].replace('\\', '/'), e[1])
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        open(dst, 'wb').write(data)
    print(len(es), 'files, size errors:', bad)
