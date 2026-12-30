r"""Taps the phone's screen at X Y, whatever is in front there (app/test/vskeep.cpp,
which run.py starts, does it within 3 seconds): press.py [X Y], by itself the OK of
the system's "Application closed" on an upright 360x640 screen."""
import os, subprocess, sys, tempfile
here = os.path.dirname(os.path.abspath(__file__)); tmp = tempfile.mkdtemp()
x, y = sys.argv[1:3] or ('180', '384')
open(os.path.join(tmp, 'press'), 'w', newline='\n').write('%s %s\n' % (x, y))
print(subprocess.run([sys.executable, os.path.join(here, 'nokia.py'), 'put', tmp, 'press', '\\\\E:\\Venetium'], capture_output=True, text=True).stdout.strip())
