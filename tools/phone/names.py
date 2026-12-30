#!/usr/bin/env python3
"""Names what lies in the engine of sample.py's picture: names.py IMAGE FILE.json
[THREAD...] (in WSL). Where the engine was loaded it finds by itself: every
thread's stack begins in start() of the C library."""
import bisect, collections, json, os, re, subprocess, sys
nm = os.environ['VS_CLANG'] + '/llvm-nm'
A, N = [], []
for l in subprocess.run([nm, '-n', '-C', sys.argv[1]], capture_output=True, text=True, errors='replace').stdout.splitlines():
    f = l.split(maxsplit=2)
    if len(f) == 3 and f[1] in 'tTwW': A.append(int(f[0], 16)); N.append(f[2])
at = {n: a for a, n in zip(A, N)}
end = A[-1] + 65536
d = json.load(open(sys.argv[2]))
votes = collections.Counter()
for t in d:
    for w in set(t['stack']):
        for known, most in (('start', 0x140), ('base::(anonymous namespace)::ThreadFunc(void*)', 0xc0)):
            low = w - at[known] - most
            delta = (low + 4095) & ~4095
            if delta <= w - at[known] and 0x50000000 < delta < 0x80000000 - 0x10000000: votes[delta] += 1
delta, n = votes.most_common(1)[0]
print('the engine is at %x (%d votes)' % (0x10000000 + delta, n))
def name(w):
    w -= delta
    if not 0x11c50000 <= w < end or w & 3: return None
    k = bisect.bisect(A, w) - 1
    return '%s+%x' % (re.sub(r'std::__Cr::', '', N[k])[:120], w - A[k])
for t in d:
    if len(sys.argv) > 3 and t['name'] not in sys.argv[3:]: continue
    seen = []
    for w in t['stack']:
        x = name(w)
        if x and x not in seen: seen.append(x)
    print('==', t['name'], 'pc %08x' % t['regs'].get('rPC', 0)); print('   ' + '\n   '.join(seen[:int(os.environ.get('DEPTH', 45))]))
