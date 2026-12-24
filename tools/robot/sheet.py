#!/usr/bin/env python3
"""Contact sheets of the robot's pictures: sheet.py OUT_PREFIX [--cols 2] [--rows 10] [--scale 1.0] FILES..."""
import argparse
from pathlib import Path
from PIL import Image, ImageDraw
ap = argparse.ArgumentParser(); ap.add_argument("out"); ap.add_argument("--cols", type=int, default=2); ap.add_argument("--rows", type=int, default=9)
ap.add_argument("--scale", type=float, default=1.0); ap.add_argument("files", nargs="+"); a = ap.parse_args()
n = a.cols * a.rows
for i in range(0, len(a.files), n):
    ims = [(Path(f).stem, Image.open(f).convert("RGB")) for f in a.files[i:i + n]]
    w, h = max(int(im.width * a.scale) for _, im in ims), max(int(im.height * a.scale) for _, im in ims)
    s = Image.new("RGB", (a.cols * (w + 4), a.rows * (h + 14)), (90, 0, 90)); d = ImageDraw.Draw(s)
    for j, (name, im) in enumerate(ims):
        x, y = j % a.cols * (w + 4), j // a.cols * (h + 14)
        s.paste(im.resize((int(im.width * a.scale), int(im.height * a.scale))), (x, y + 12)); d.text((x + 2, y), name, fill="white")
    s.save(f"{a.out}{i // n:02d}.png")
