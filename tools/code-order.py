#!/usr/bin/env python3
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
"""Which of the engine's functions run, for the linker to lay them together: a page of
code that a phone fetches from its flash then has others in it that are wanted too.

    code-order.py run NAME SCRIPT [SWITCH...]   the engine under qemu-arm does SCRIPT (as
                                    VSRUN_SCRIPT); what ran goes to ~/vs/order/NAME.txt
    code-order.py sum [NAME...]     how many pages that is now, and packed; writes the
                                    functions' names to ~/vs/order/order.txt

Inside tools/vs, with the engine that is to be laid out anew. The build takes the order from
tools/code-order.txt.xz (xz -9e of order.txt); names it does not find any more it passes over."""
import bisect, collections, os, re, subprocess, sys, threading
W = os.environ.get('VS_WORK') or os.path.expanduser('~/vs')
E = os.environ.get('ENGINE') or os.environ['VS_OUT'] + '/venetium_engine'
O = os.path.expanduser('~/vs/order')
BASE = 0x10000000   # libc/image.ld

def run(name, script, switches):
    d = '%s/%s' % (O, name); subprocess.run(['rm', '-rf', d]); os.makedirs(d + '/home/profile')
    open(d + '/home/profile/settings', 'w').write('language=ru\n')
    os.mkfifo(d + '/f')
    first = {}
    def read():
        # (A block of code is told once, when it is translated: "IN:", then its lines.)
        begins = False
        with open(d + '/f', errors='replace') as f:
            for l in f:
                if l.startswith('0x'):
                    a = int(l[2:l.index(':')], 16)
                    # (Where a block begins is in a function that runs; for what is read of it, by 64 bytes.)
                    if begins: first.setdefault(a | 1, 0); begins = False
                    first.setdefault(a & ~63, 0)
                elif l.startswith('IN:'): begins = True
    t = threading.Thread(target=read); t.start()
    env = dict(os.environ, VENETIUM_HOME=d + '/home', VSRUN_KERNEL='own', VSRUN_SCRIPT=script, VSRUN_FILMS='1', VSRUN_SOUND=d + '/sound', VSRUN_TRACE='1')
    with open(d + '/log', 'w') as log:
        r = subprocess.run(['timeout', '300', 'qemu-arm', '-d', 'in_asm', '-D', d + '/f', '-cpu', 'arm1176', W + '/vsrun', E, '--vs-update-url=http://127.0.0.1:1/none', *switches], env=env, stdout=log, stderr=log)
    t.join()
    at = int(re.search(r'code at (?:0x)?([0-9a-f]+)', open(d + '/log', errors='replace').read()).group(1), 16)
    size = 0x0c000000
    mine = [a - at + BASE for a in first if at <= a < at + size]
    open('%s/%s.txt' % (O, name), 'w').write('\n'.join('%x' % a for a in mine) + '\n')
    for f in os.listdir(d):
        if f.startswith('sound') or f == 'f': os.remove(d + '/' + f)
    print('%s: ended with %d, %d KB of code ran' % (name, r.returncode, sum(not a & 1 for a in mine) // 16))

def functions():
    f = []
    for l in subprocess.run([os.environ['VS_CLANG'] + '/llvm-nm', '-S', '-n', E], capture_output=True, text=True, errors='replace').stdout.splitlines():
        p = l.split(None, 3)
        if len(p) == 4 and p[2] in 'tTwW' and int(p[1], 16): f.append((int(p[0], 16) & ~1, int(p[1], 16), p[3]))
    return f

def total(names):
    names = names or sorted(n[:-4] for n in os.listdir(O) if n.endswith('.txt') and n != 'order.txt')
    f = functions(); starts = [x[0] for x in f]
    ran, order, lines = set(), [], set()
    for n in names:
        mine = [int(x, 16) for x in open('%s/%s.txt' % (O, n)).read().split()]
        before = len(order)
        for a in mine:
            if not a & 1: lines.add(a); continue
            k = bisect.bisect_right(starts, a) - 1
            if k >= 0 and f[k][0] + f[k][1] > a and f[k][0] not in ran: ran.add(f[k][0]); order.append(k)
        print('%s: %d pages of 4 KB (%d KB); %d functions more' % (n, len({a >> 12 for a in mine}), len({a >> 12 for a in mine}) * 4, len(order) - before))
    pages = {p for k in order for p in range(f[k][0] >> 12, (f[k][0] + f[k][1] - 1 >> 12) + 1)}
    print('code that ran: %d KB; it lies in %d KB of pages; its %d functions packed: %d KB; all of the code: %d KB' % (
        len(lines) // 16, len({a >> 12 for a in lines}) * 4, len(order), sum(f[k][1] for k in order) // 1024, sum(x[1] for x in {(y[0], y[1]) for y in f}) // 1024))
    # (Every name of a place: which of them its section has the linker knows.)
    names_at = collections.defaultdict(list)
    for a, s, n in f: names_at[a].append(n)
    with open(O + '/order.txt', 'w') as out:
        for k in order: out.write(''.join(n + '\n' for n in names_at[f[k][0]]))

if sys.argv[1] == 'run': run(sys.argv[2], sys.argv[3], sys.argv[4:])
else: total(sys.argv[2:])
