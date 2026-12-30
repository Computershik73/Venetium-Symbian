r"""Read files from the phone through CODA (FileSystem service).

usage: coda_fetch.py COM28 <remote> <local> [<remote> <local> ...]
e.g.   coda_fetch.py COM28 C:\Data\Sup\sup.log sup.log C:\Data\Sup\crash-sup.log crash-sup.log
"""
import base64
import sys

from coda import Rpc

rpc = Rpc(sys.argv[1])
pairs = sys.argv[2:]
for remote, local in zip(pairs[::2], pairs[1::2]):
    r = rpc.call("FileSystem", "open", remote, 1, {})  # TCF_O_READ
    if not r or not isinstance(r[-1], str):
        print("open %s: %s" % (remote, r))
        continue
    handle, data = r[-1], b""
    while True:
        r = rpc.call("FileSystem", "read", handle, len(data), 4096)  # -> data, error, eof
        chunk = base64.b64decode(r[0]) if r and isinstance(r[0], str) else b""
        data += chunk
        if not chunk or r[-1] is True:
            break
    rpc.call("FileSystem", "close", handle)
    with open(local, "wb") as f:
        f.write(data)
    print("%s -> %s (%d bytes)" % (remote, local, len(data)))
