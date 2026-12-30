#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Where every thread of a running vsrun is: threads.sh PID [LOG with its output].
# (Below qemu: a stack that ends in the loader or in a system call shows it.)
python3 -c "
import ctypes,os,sys,time
libc=ctypes.CDLL(None); p=int(sys.argv[1])
for t in sorted(int(x) for x in os.listdir('/proc/%d/task'%p)):
    try: print(t, open('/proc/%d/task/%d/comm'%(p,t)).read().strip())
    except OSError: continue
    libc.syscall(234,p,t,10); time.sleep(0.02)
" "$1"
