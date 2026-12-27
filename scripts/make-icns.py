#!/usr/bin/env python3
"""Build assets/icons/hfsnet.icns from the PNG icon set.

The .icns container is a simple sequence of typed PNG entries, so
this needs no macOS tooling (iconutil) and can run anywhere.
Regenerate after changing the icon PNGs:

    python3 scripts/make-icns.py
"""
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ICONS = ROOT / "assets" / "icons"

# icns entry type -> PNG size in pixels.  The @2x entries reuse the
# next-larger PNG (e.g. ic13 is 128pt at 2x = 256px).
ENTRIES = [
    (b"icp4", 16),
    (b"icp5", 32),
    (b"ic11", 32),    # 16pt @2x
    (b"ic12", 64),    # 32pt @2x
    (b"ic07", 128),
    (b"ic13", 256),   # 128pt @2x
    (b"ic08", 256),
    (b"ic14", 512),   # 256pt @2x
    (b"ic09", 512),
    (b"ic10", 1024),  # 512pt @2x
]


def main() -> None:
    body = b""
    for kind, size in ENTRIES:
        png = (ICONS / f"hfsnet_{size}x{size}.png").read_bytes()
        body += kind + struct.pack(">I", len(png) + 8) + png
    out = ICONS / "hfsnet.icns"
    out.write_bytes(b"icns" + struct.pack(">I", len(body) + 8) + body)
    print(f"wrote {out} ({out.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
