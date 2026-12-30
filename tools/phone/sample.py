"""Where the running browser's threads are: sample.py COM32 OUT.json [SAMPLES [THREAD-NAME-OR-NUMBER...]]
Attaches through CODA, stops each thread for a moment, reads its registers and
stack. tools/phone/names.py names what lies in the engine. (After Sup's
coda_sample.py.)"""
import base64, json, sys, time
from coda import Rpc

port, out = sys.argv[1:3]
samples = int(sys.argv[3]) if len(sys.argv) > 3 else 1
only = sys.argv[4:]
first = lambda r, kind: next((v for v in (r or []) if isinstance(v, kind)), None)
rpc = Rpc(port)
pid = None
for service in ('RunControl', 'Processes'):
    for p in first(rpc.call(service, 'getChildren', *((None,) if service == 'RunControl' else (None, False))), list) or []:
        if (first(rpc.call(service, 'getContext', p), dict) or {}).get('Name', '').startswith('venetium.exe'):
            pid = p
            if service == 'Processes': print('attach', p, rpc.call('Processes', 'attach', p))
    if pid: break
if not pid: sys.exit('not running')
threads = first(rpc.call('RunControl', 'getChildren', pid), list) or []
names = {t: (first(rpc.call('RunControl', 'getContext', t), dict) or {}).get('Name', t) for t in threads}
print(pid, len(threads), 'threads:', ' '.join(names.values()))
found, regids = [], {}
try:
    for n in range(samples):
        for t in threads:
            if only and names[t] not in only: continue
            rpc.call('RunControl', 'suspend', t)
            try:
                if t not in regids:
                    ids = first(rpc.call('Registers', 'getChildren', t), list) or []
                    if len(ids) == 1: ids = first(rpc.call('Registers', 'getChildren', ids[0]), list) or []
                    regids[t] = ids
                raw = base64.b64decode(first(rpc.call('Registers', 'getm', [[i, 0, 4] for i in regids[t]]), str) or '')
                regs = {i.split('.')[-1]: int.from_bytes(raw[4 * k:4 * k + 4], 'big') for k, i in enumerate(regids[t])}
                stack = b''
                sp = regs.get('rSP', 0)
                while sp and len(stack) < (16384 if only else 4096):
                    part = base64.b64decode(first(rpc.call('Memory', 'get', t, sp + len(stack), 1, 2048, 1), str) or '')
                    if not part: break
                    stack += part
                found.append({'name': names[t], 'regs': regs, 'stack': [int.from_bytes(stack[i:i + 4], 'little') for i in range(0, len(stack) - 3, 4)]})
            finally:
                rpc.call('RunControl', 'resume', t, 0, 1)
        time.sleep(0.3)
finally:
    print('detach', rpc.call('Processes', 'detach', pid))
json.dump(found, open(out, 'w'))
print(len(found), 'taken')
