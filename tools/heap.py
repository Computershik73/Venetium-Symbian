#!/usr/bin/env python3
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
"""Adds up the engine's heap.txt (--vs-heap, engine/venetium_symbian/shell/vs_heap.h) by who
asked for the memory: heap.py IMAGE heap.txt [LINES] [WORD]; WORD: only ways with that name."""
import bisect, collections, os, re, subprocess, sys
nm = os.environ.get('VS_CLANG', os.path.expanduser('~/vi/src/third_party/llvm-build/Release+Asserts/bin')) + '/llvm-nm'
A, N = [], []
for l in subprocess.run([nm, '-n', '-C', sys.argv[1]], capture_output=True, text=True, errors='replace').stdout.splitlines():
    f = l.split(None, 2)
    if len(f) == 3 and f[1] in 'tTwW': A.append(int(f[0], 16)); N.append(re.sub(r'std::__Cr::', '', f[2]))
at = {}
def name(a):
    if a not in at:
        k = bisect.bisect(A, a) - 1
        # (A return address: just behind a call. The words for data in between are none.)
        at[a] = re.sub(r'\(.*', '', N[k])[:110] if k >= 0 and A[k] < a and not a & 3 else ''
    return at[a]
DULL = re.compile(r'^(partition_alloc|allocator_shim|base::(allocator|internal|debug|RefCounted)|venetium::Heap|operator |void partition_alloc|unsigned int partition|__|std::|vector<|blink::(Vector|VectorB|PartitionAllocator|HashTable|Partitions)|malloc|calloc|realloc|memalign|ShimC|void\* )|::Heap::')
rows = [l.split() for l in open(sys.argv[2])]
# (Where vs_entry was then says how far the image was moved.)
moved = int(rows.pop(0)[0], 16) - next(a for a, n in zip(A, N) if n == 'vs_entry')
lines = int(sys.argv[3]) if len(sys.argv) > 3 else 45; word = sys.argv[4] if len(sys.argv) > 4 else None
sums, ways, total = collections.Counter(), {}, 0
for r in rows:
    w = int(r[0]); total += w
    way = []
    for x in r[2:]:
        n = name(int(x, 16) - moved)
        if n and not DULL.search(n) and (not way or way[-1] != n): way.append(n)
    if word and not any(word in n for n in way): continue
    key = tuple(way[:3]); sums[key] += w; ways.setdefault(key, way)
print('%d KB in %d' % (total >> 10, len(rows)))
for key, w in sums.most_common(lines): print('%6d KB  %s' % (w >> 10, '  <-  '.join(ways[key][:7])[:330]))
