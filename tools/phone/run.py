r"""Starts a program on the phone under CODA and tells what happens to it.

  run.py COM32 [--seconds N] [--kill] [--install E:\Venetium.sis] [--exe NAME UID] [--debug]

--kill ends one that runs; --install installs a package that is on the phone
already (tools/phone/nokia.py put: 80 MB in a minute, by CODA it would be 35);
--debug starts it under the debugger: then this script has to stay, since the
program stands still at each library it loads until it is told to go on. CODA must run on the phone. coda.py is
that of Sup (platform/symbian/debug, GPL-3.0), whose README tells its ways.
"""
import base64, bisect, json, os, subprocess, sys, time
from coda import Coda, hello, js

a = sys.argv
opt = lambda k, d=None: a[a.index(k) + 1] if k in a else d
exe, uid = (a[a.index('--exe') + 1], a[a.index('--exe') + 2]) if '--exe' in a else ('venetium.exe', 'e7a80020')
seconds = float(opt('--seconds', 60))
T0 = time.time()
pending, seen = {}, {'exited': set(), 'stops': 0}


def out(s): print('%6.1f %s' % (time.time() - T0, s), flush=True)


def parse(b):
    try: return json.loads(b.decode('utf-8', 'replace'))
    except ValueError: return b.decode('utf-8', 'replace')


def on(m):
    kind, payload = m
    if kind == 'pong':
        c.pong = True
        c.send_raw(b'E\0Locator\0Hello\0["Locator"]\0')
        return
    if kind != 'msg': return
    p = payload.split(b'\0')
    if p[0] in (b'R', b'N'):
        v = [parse(x) for x in p[2:] if x]
        cb = pending.pop(p[1].decode(), None)
        if cb: cb(v)
        return
    if p[0] != b'E': return
    what, v = p[1].decode() + '.' + p[2].decode(), [parse(x) for x in p[3:] if x]
    if what == 'RunControl.contextSuspended':
        info = v[3] if len(v) > 3 and isinstance(v[3], dict) else {}
        if v[2] == 'Shared Library':
            if exe in info.get('Name', '').lower(): seen['code'] = info.get('CodeAddress', 0)
            if 'enetium' in info.get('Name', ''): out('load %s code %#x' % (info['Name'], info.get('CodeAddress', 0)))
            c.cmd('RunControl', 'resume', js(v[0], 0, 1))
            return
        seen['stops'] += 1
        out('STOP %s pc %08x%s: %s %s' % (v[0], v[1] & 0xffffffff, name(v[1]), v[2], json.dumps(info)[:400]))
        seen['ask'] = v[0]
        return
    if what == 'Processes.exited' and v[0] == seen.get('mine'): seen['exited'].add(v[0])
    if what.startswith('Logging') or what == 'Processes.exited':
        out('%s %s' % (what, json.dumps(v)[:230]))


# --sym FILE: names for what of the stack lies in the program (link-exe.sh's .sym, linked at 0x8000)
names = []
if '--sym' in a:
    nm = os.environ.get('VS_NM', r'C:\Symbian\gcc14\gcc-14.2.0\bin\arm-none-symbianelf-nm.exe')
    for l in subprocess.run([nm, '-C', '-n', opt('--sym')], capture_output=True, text=True).stdout.splitlines():
        f = l.split(None, 2)
        if len(f) == 3 and f[1] in 'tTwW' and f[2][0] != '$': names.append((int(f[0], 16) & ~1, f[2]))


def name(x):
    if not names or not seen.get('code'): return ''
    x = (x & 0xfffffffe) - seen['code'] + 0x8000
    if not names[0][0] <= x < names[-1][0] + 4096: return ''
    i = bisect.bisect_right(names, (x, chr(0x10ffff))) - 1
    return ' %s+%x' % (names[i][1][:90], x - names[i][0])


def look(ctx):
    r = ask('Registers', 'getChildren', js(ctx)) or []
    ids = next((x for x in r if isinstance(x, list)), [])
    if len(ids) == 1:
        r = ask('Registers', 'getChildren', js(ids[0])) or []
        ids = next((x for x in r if isinstance(x, list)), [])
    r = ask('Registers', 'getm', json.dumps([[i, 0, 4] for i in ids], separators=(',', ':')).encode()) or []
    raw = next((base64.b64decode(x) for x in r if isinstance(x, str)), b'')
    regs = {i.split('.')[-1]: int.from_bytes(raw[4 * k:4 * k + 4], 'big') for k, i in enumerate(ids)}
    out('  ' + ' '.join('%s=%08x' % x for x in regs.items()))
    sp = regs.get('rSP') or regs.get('rR13')
    if not sp: return
    r = ask('Memory', 'get', js(ctx, sp, 1, 3072, 1)) or []
    raw = next((base64.b64decode(x) for x in r if isinstance(x, str)), b'')
    for k in range(0, len(raw) - 3, 4):
        x = int.from_bytes(raw[k:k + 4], 'little')
        if name(x) or 0x80000000 <= x < 0x82000000: out('    sp+%03x %08x%s' % (k, x, name(x)))


def ask(service, command, args, timeout=20):
    got = []
    t = c.cmd(service, command, args)
    pending[t] = lambda v: got.append(v)
    end = time.time() + timeout
    while not got and time.time() < end: c.pump(0.1, on)
    pending.pop(t, None)
    return got[0] if got else None


c = Coda(a[1])
if not hello(c, on): sys.exit('no answer from CODA on ' + a[1])
r = ask('SymbianOSData', 'findRunningProcesses', js(exe, uid)) or []
running = next((x for x in r if isinstance(x, list)), [])
out('running: %s' % running)
if '--kill' in a:
    for i in running: out('kill %s: %s' % (i, ask('RunControl', 'terminate', js(i))))
if '--install' in a:
    out('installing %s' % opt('--install'))
    out('install: %s' % (ask('SymbianInstall', 'install', js(opt('--install'), 'C'), 900),))
def start(what, its_uid, debug):
    c.cmd('Settings', 'set', js('') + b'\0' + js(['exeToLaunch', 'addExecutables', 'addLibraries', 'logUserTraces', 'attachAllWithLibraries']) + b'\0' + js([what, {what: its_uid}, [], True, False]))
    c.pump(1, on)
    return ask('Processes', 'start', js('', what, [], [], debug), 60)


# The phone stays awake and unlocked meanwhile (app/test/vskeep.cpp).
if not next((x for x in ask('SymbianOSData', 'findRunningProcesses', js('vskeep.exe', 'e7a80027')) or [] if isinstance(x, list)), []):
    r = start('vskeep.exe', 'e7a80027', False)
    out('keeps awake: %s' % (r[0].get('ID') if r and isinstance(r[0], dict) else r))
if seconds:
    c.cmd('Settings', 'set', js('') + b'\0' + js(['exeToLaunch', 'addExecutables', 'addLibraries', 'logUserTraces', 'attachAllWithLibraries']) + b'\0' + js([exe, {exe: uid}, [], True, False]))
    c.pump(2, on)
    r = ask('Processes', 'start', js('', exe, [], [], '--debug' in a), 60)
    seen['mine'] = r[0].get('ID') if r and isinstance(r[0], dict) else None
    out('started %s' % (seen['mine'] or r))
    end = time.time() + seconds
    while time.time() < end and not seen['exited'] and seen['stops'] < 3:
        c.pump(0.5, on)
        if seen.get('ask'): look(seen.pop('ask'))
    out('exited' if seen['exited'] else 'stopped' if seen['stops'] else 'still running')
