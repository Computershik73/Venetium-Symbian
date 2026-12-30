#!/usr/bin/env python3
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
"""Names the addresses of a crash: where.py IMAGE [LOG] (or the log on stdin).

Reads vsrun's "WHERE ..." (addresses as linked) and a phone's "WAY ..." (distances
from the start of the code) below its "FAULT ..."."""
import bisect, os, re, subprocess, sys
nm = os.environ.get('VS_CLANG', os.path.expanduser('~/vi/src/third_party/llvm-build/Release+Asserts/bin')) + '/llvm-nm'
A, N = [], []
for l in subprocess.run([nm, '-n', '-C', sys.argv[1]], capture_output=True, text=True, errors='replace').stdout.splitlines():
    f = l.split(maxsplit=2)
    if len(f) == 3 and re.fullmatch('[0-9a-f]+', f[0]) and f[1] in 'tTwWrRdDbB': A.append(int(f[0], 16)); N.append(f[2])
def name(a):
    k = bisect.bisect(A, a) - 1
    return '%x %s+%x' % (a, N[k][:150], a - A[k]) if k >= 0 else '%x' % a
# (The line may be cut off, and what was in the buffer before comes after it.)
log = (open(sys.argv[2], errors='replace') if len(sys.argv) > 2 else sys.stdin).read().replace('\0', ' ').splitlines()
for i, l in enumerate(log):
    if l.startswith('WHERE '): print('\n'.join(name(int(x, 16)) for x in l.split()[1:] if x != '0' and re.fullmatch('[0-9a-f]+', x)))
    elif l.startswith(('FAULT ', 'stack ')): print(l)
    elif l.startswith('WAY'): print('\n'.join(name(int(x, 16) + 0x10000000) for x in l.split()[1:]))
    elif l.startswith(('CRASH', 'regs')): print(l)
