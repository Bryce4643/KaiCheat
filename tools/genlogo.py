#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Makes KaiCheat Manager's logo files from the artwork (a logo on black):

    manager/icon.jpg             256x256, the app's icon in the HOME menu
    manager/data/logo_small.png  the header's logo, black made transparent
    manager/data/logo_big.png    the loading screen's

    python tools/genlogo.py [manager/art/logo.jpg]
"""
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
SMALL, BIG = 60, 220


def main():
    src = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "manager" / "art" / "logo.jpg"
    art = Image.open(src).convert("RGB")
    # The logo's extent: anything clearly brighter than the black around it.
    x0, y0, x1, y1 = art.convert("L").point(lambda v: 255 if v > 30 else 0).getbbox()
    side = int(max(x1 - x0, y1 - y0) * 1.08)
    cx, cy = (x0 + x1) // 2, (y0 + y1) // 2
    box = (cx - side // 2, cy - side // 2, cx - side // 2 + side, cy - side // 2 + side)
    square = art.crop(box)

    square.resize((256, 256), Image.LANCZOS).save(ROOT / "manager" / "icon.jpg", quality=92)

    # Black to transparent, with a soft edge.
    alpha = Image.new("L", square.size)
    px, a = square.load(), alpha.load()
    for y in range(square.height):
        for x in range(square.width):
            m = max(px[x, y])
            a[x, y] = 0 if m <= 14 else 255 if m >= 40 else (m - 14) * 255 // 26
    rgba = square.copy()
    rgba.putalpha(alpha)
    (ROOT / "manager" / "data").mkdir(exist_ok=True)
    for name, size in (("logo_small", SMALL), ("logo_big", BIG)):
        rgba.resize((size, size), Image.LANCZOS).save(ROOT / "manager" / "data" / f"{name}.png", optimize=True)
    print("crop", box, "->", ROOT / "manager" / "icon.jpg", "and", SMALL, BIG)


if __name__ == "__main__":
    main()
