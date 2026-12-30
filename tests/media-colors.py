#!/usr/bin/env python3
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
"""tests/media.sh: whether tests/pages/film.mp4's stripes have their colors in a
picture of the screen: media-colors.py PICTURE."""
import sys
from PIL import Image

picture = Image.open(sys.argv[1]).convert("RGB")
got = [picture.getpixel((x, 180)) for x in (30, 95, 150, 210, 270, 330)]
want = [(255, 0, 0), (0, 255, 0), (255, 255, 0), (0, 0, 255), (255, 0, 255), (0, 255, 255)]
print("  colors:", got)
# (The player's own buttons darken the lower part: only how they stand to each other.)
light = max(max(g) for g in got) or 1
sys.exit(max(abs(a * 255 // light - b) for g, w in zip(got, want) for a, b in zip(g, w)) > 24)
