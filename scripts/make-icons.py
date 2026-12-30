#!/usr/bin/env python3
"""Regenerate the icon PNG set and .ico from assets/hfsnet_icon.png.

The master artwork has the rounded square on a white background; the
exterior white is knocked out to transparency (flood fill from the
edges, so white inside the artwork is kept) before downscaling.
The .icns is built separately by scripts/make-icns.py.

Requires Pillow and numpy. Run from the repository root:
    python3 scripts/make-icons.py
    python3 scripts/make-icns.py
"""
import shutil
from collections import deque
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
MASTER = ROOT / "assets" / "hfsnet_icon.png"
ICONS = ROOT / "assets" / "icons"
SIZES = [16, 20, 24, 32, 40, 48, 64, 72, 96, 128, 256, 512, 1024]
ICO_SIZES = [(16, 16), (24, 24), (32, 32), (48, 48), (64, 64),
             (128, 128), (256, 256)]


def knock_out_exterior_white(im: Image.Image) -> Image.Image:
    """Make the near-white region connected to the border transparent."""
    rgb = im.convert("RGB")
    a = np.asarray(rgb).astype(np.int16)
    h, w, _ = a.shape
    white = a.min(axis=2) > 235
    seen = np.zeros((h, w), bool)
    dq = deque()
    for x in range(w):
        for y in (0, h - 1):
            if white[y, x] and not seen[y, x]:
                seen[y, x] = True
                dq.append((y, x))
    for y in range(h):
        for x in (0, w - 1):
            if white[y, x] and not seen[y, x]:
                seen[y, x] = True
                dq.append((y, x))
    while dq:
        y, x = dq.popleft()
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            ny, nx = y + dy, x + dx
            if 0 <= ny < h and 0 <= nx < w and white[ny, nx] \
                    and not seen[ny, nx]:
                seen[ny, nx] = True
                dq.append((ny, nx))
    alpha = np.where(seen, 0, 255).astype(np.uint8)
    # Soften the anti-aliased edge against the knocked-out exterior.
    alpha_im = Image.fromarray(alpha).filter(
        ImageFilter.GaussianBlur(max(1.0, w / 1024 * 1.2)))
    out = rgb.convert("RGBA")
    out.putalpha(alpha_im)
    return out


def main() -> None:
    master = knock_out_exterior_white(Image.open(MASTER))
    master.save(MASTER)
    print(f"{MASTER.relative_to(ROOT)}: {master.size} RGBA")
    for s in SIZES:
        out = ICONS / f"hfsnet_{s}x{s}.png"
        master.resize((s, s), Image.LANCZOS).save(out)
        print(out.relative_to(ROOT))
    ico = ICONS / "hfsnet.ico"
    master.resize((256, 256), Image.LANCZOS).save(ico, sizes=ICO_SIZES)
    shutil.copyfile(ico, ROOT / "gui" / "hfsnet.ico")
    print(ico.relative_to(ROOT), "and gui/hfsnet.ico")


if __name__ == "__main__":
    main()
