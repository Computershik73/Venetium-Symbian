r"""Has the browser on the phone do lines of app/venetium/remote.h, and fetches the
pictures: do.py OUTDIR LINE [LINE...]; a line "shot NAME" is a picture NAME.png,
"until SECONDS" waits for the page to have loaded (by the browser's log)."""
import os, re, subprocess, sys, tempfile, time
here = os.path.dirname(os.path.abspath(__file__)); out = sys.argv[1]; tmp = tempfile.mkdtemp()
def nokia(*a): return subprocess.run([sys.executable, os.path.join(here, 'nokia.py'), *a], capture_output=True, text=True, encoding='utf-8', errors='replace').stdout
def send(lines):
    open(os.path.join(tmp, 'do.txt'), 'w', encoding='utf-8', newline='\n').write('\n'.join(lines) + '\n')
    r = nokia('put', tmp, 'do.txt', '\\\\E:\\Venetium')
    if 'copied' not in r: print('not sent:', r.strip())
def there(name): return re.search(r'(\d+) \S+ \S+ ' + re.escape(name) + r'\s*$', nokia('ls', '\\\\E:\\Venetium'), re.M)
def log():
    p = os.path.join(tmp, 'v.log')
    subprocess.run([sys.executable, os.path.join(here, 'fetch.py'), 'COM32', 'E:\\Venetium\\venetium.log', p], capture_output=True)
    return open(p, errors='replace').read() if os.path.exists(p) else ''
batch = []
def flush():
    global batch
    if batch: send(batch)
    batch = []
t0 = time.time()
for line in sys.argv[2:]:
    if line.startswith('shot'):
        name = (line.split() + ['shot'])[1]
        before = nokia('ls', '\\\\E:\\Venetium')
        batch.append('js 0' if False else 'shot'); flush()
        for _ in range(12):
            time.sleep(2)
            now = nokia('ls', '\\\\E:\\Venetium')
            if 'shot.raw' in now and 'shot.part' not in now and 'do.txt' not in now: break
        nokia('get', '\\\\E:\\Venetium', 'shot.raw', tmp)
        r = subprocess.run([sys.executable, os.path.join(here, 'shot.py'), os.path.join(tmp, 'shot.raw'), os.path.join(out, name + '.png')], capture_output=True, text=True)
        print('%.0f s: %s.png %s' % (time.time() - t0, name, (r.stdout + r.stderr).strip()[-60:]), flush=True)
    elif line.startswith('until'):
        flush(); n = log().count('loading 0'); end = time.time() + float(line.split()[1])
        while time.time() < end:
            time.sleep(3); l = log()
            if l.count('loading 0') > n: break
        print('%.0f s: %s' % (time.time() - t0, [x for x in l.splitlines() if 'loading' in x][-2:]), flush=True)
    else: batch.append(line)
flush()
