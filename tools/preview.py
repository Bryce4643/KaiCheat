#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Puts what tests/overlay_preview.c drew over a screenshot, as the overlay
places it (corners left out as overlay.c does), and saves PNGs.

    python tools/preview.py <dir with .rgba files> <screenshot> <out dir>
"""
import re
import sys
from pathlib import Path

from PIL import Image


def corner_inset(k, r):
    dy = 2 * r - 2 * k - 1
    for j in range(r):
        dx = 2 * r - 2 * j - 1
        if dx * dx + dy * dy <= 4 * r * r:
            return j
    return r


def load(path):
    m = re.search(r"_(\d+)x(\d+)_r(\d+)\.rgba$", path.name)
    w, h, r = (int(v) for v in m.groups())
    img = Image.frombytes("RGBA", (w, h), path.read_bytes())
    mask = Image.new("L", (w, h), 255)
    for k in range(r):
        inset = corner_inset(k, r)
        for row in (k, h - 1 - k):
            for x in list(range(inset)) + list(range(w - inset, w)):
                mask.putpixel((x, row), 0)
    return img, mask


def main():
    src, shot, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    out.mkdir(parents=True, exist_ok=True)
    for size, (fw, fh), margin in (("small", (1280, 720), 12), ("large", (1920, 1080), 18)):
        frame = Image.open(shot).convert("RGBA").resize((fw, fh))
        menu, mmask = load(next(src.glob(f"menu_{size}_*.rgba")))
        frame.paste(menu, (margin, margin), mmask)
        fps, fmask = load(next(src.glob(f"fps_{size}_*.rgba")))
        frame.paste(fps, (fw - margin - fps.width, margin), fmask)
        toast, tmask = load(next(src.glob(f"toast_{size}_*.rgba")))
        frame.paste(toast, (margin, fh - margin - toast.height - 40), tmask)
        frame.convert("RGB").save(out / f"overlay_{size}.png")
        print(out / f"overlay_{size}.png")


if __name__ == "__main__":
    main()
