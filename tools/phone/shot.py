# shot.py FILE.raw FILE.png: a picture of the phone's screen (app/venetium/remote.cpp)
import sys
from PIL import Image
b = open(sys.argv[1], 'rb').read()
head, data = b.split(b'\n', 1)
w, h = map(int, head.split()[1:])
Image.frombytes('RGB', (w, h), data[:w * h * 4], 'raw', 'BGRX').save(sys.argv[2])
print(w, h)
