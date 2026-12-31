#!/usr/bin/env python3
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
"""tests/media.sh: whether tests/pages/film.mp4's stripes have their colors in a
picture of the screen: media-colors.py PICTURE. Or (whole) whether the stand-in's film,
of one color with a white bar, fills all of its place."""
import sys
from PIL import Image

picture = Image.open(sys.argv[1]).convert("RGB")
got = [picture.getpixel((x, 180)) for x in (30, 95, 150, 210, 270, 330)]
if sys.argv[2:] == ["whole"]:
    # (From side to side, and near its top; the bar hides one of them at most.)
    got += [picture.getpixel((x, y)) for x in (12, 180, 346) for y in (150, 170)]
    print("  colors:", got)
    usual = max(set(got), key=got.count)
    sys.exit(max(usual) < 60 or sum(max(abs(a - b) for a, b in zip(g, usual)) > 40 for g in got) > 2)
want = [(255, 0, 0), (0, 255, 0), (255, 255, 0), (0, 0, 255), (255, 0, 255), (0, 255, 255)]
print("  colors:", got)
# (The player's own buttons darken the lower part: only how they stand to each other.)
light = max(max(g) for g in got) or 1
sys.exit(max(abs(a * 255 // light - b) for g, w in zip(got, want) for a, b in zip(g, w)) > 24)
