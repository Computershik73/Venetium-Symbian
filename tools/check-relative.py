#!/usr/bin/env python3
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
"""Finds objects whose code or data find one another by distance.

The image's two parts are placed apart (libc/image.ld), so a distance from the
code to a variable, or back, is wrong on a phone, without a word. The linker
does not mind; this reads the objects: check-relative.py DIRECTORY-or-FILE..."""
import os, struct, sys
from concurrent.futures import ProcessPoolExecutor
REL32 = 3   # R_ARM_REL32. (Ways by the GOT are right: it is in the code's part.)
def check(path):
    b = open(path, 'rb').read(); out = []
    if b[:4] != b'\x7fELF' or b[18] != 40: return out
    shoff, = struct.unpack_from('<I', b, 32); n, stri = struct.unpack_from('<HH', b, 48)
    sh = [struct.unpack_from('<10I', b, shoff + 40 * i) for i in range(n)]
    def name(off, tab): e = b.index(b'\0', sh[tab][4] + off); return b[sh[tab][4] + off:e].decode(errors='replace')
    def writable(i): return i < n and sh[i][2] & 1 and not name(sh[i][0], stri).startswith(('.data.rel.ro', '.init_array', '.tdata', '.fini_array'))
    for s in sh:
        if s[1] != 9: continue
        target = s[7]; tn = name(sh[target][0], stri)
        if not sh[target][2] & 2 or tn.startswith(('.ARM.ex', '.debug')): continue
        syms = s[6]; strtab = sh[syms][6]
        for k in range(s[5] // 8):
            off, info = struct.unpack_from('<II', b, s[4] + 8 * k); t = info & 255
            if t != REL32: continue
            st = struct.unpack_from('<IIIBBH', b, sh[syms][4] + 16 * (info >> 8)); sn = name(st[0], strtab)
            if st[5] and st[5] < n and writable(st[5]) == bool(writable(target)): continue   # within one part
            out.append('%s: %s+%x -> %s (type %d)' % (path, tn, off, sn or 'section %s' % name(sh[st[5]][0], stri), t))
            break
    return out
if __name__ == '__main__':
    files = []
    for a in sys.argv[1:]:
        if os.path.isdir(a):
            for d, _, f in os.walk(a): files += [os.path.join(d, x) for x in f if x.endswith('.o')]
        else: files.append(a)
    bad = 0
    with ProcessPoolExecutor(4) as pool:
        for r in pool.map(check, files, chunksize=64):
            for l in r: print(l); bad += 1
    print('%d objects, %d places' % (len(files), bad)); sys.exit(bad != 0)
