#!/usr/bin/env python3
"""Generate the original CSE Android launcher icon (CC0-1.0)."""

from __future__ import annotations

import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "android" / "res" / "mipmap-xxxhdpi" / "ic_launcher.png"
S = 432
SS = 3
N = S * SS


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(len(a)))


def main() -> None:
    img = Image.new("RGBA", (N, N), (8, 11, 32, 255))
    px = img.load()
    top, bottom = (8, 11, 32), (38, 20, 69)
    for y in range(N):
        for x in range(N):
            t = y / (N - 1)
            r = lerp(top, bottom, t)
            # Violet nebula glow from the upper right, cyan from the lower left.
            g1 = math.exp(-(((x - 0.80 * N) / (0.42 * N)) ** 2 + ((y - 0.16 * N) / (0.42 * N)) ** 2))
            g2 = math.exp(-(((x - 0.20 * N) / (0.46 * N)) ** 2 + ((y - 0.86 * N) / (0.46 * N)) ** 2))
            px[x, y] = (
                min(255, int(r[0] + 62 * g1 + 6 * g2)),
                min(255, int(r[1] + 26 * g1 + 42 * g2)),
                min(255, int(r[2] + 115 * g1 + 64 * g2)),
                255,
            )
    # Soft floor ring.
    ring = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    rd = ImageDraw.Draw(ring)
    c = (N // 2, int(N * 0.57))
    rx, ry = int(N * 0.36), int(N * 0.20)
    rd.ellipse((c[0] - rx, c[1] - ry, c[0] + rx, c[1] + ry), outline=(105, 232, 245, 170), width=10 * SS)
    rd.ellipse((c[0] - int(rx * 0.72), c[1] - int(ry * 0.72), c[0] + int(rx * 0.72), c[1] + int(ry * 0.72)), outline=(255, 211, 122, 135), width=5 * SS)
    glow = ring.filter(ImageFilter.GaussianBlur(16 * SS))
    img = Image.alpha_composite(img, glow)
    img = Image.alpha_composite(img, ring)
    # Faceted central crystal.
    cx, cy = N // 2, int(N * 0.49)
    top_pt = (cx, cy - int(N * 0.305))
    bottom_pt = (cx + int(N * 0.015), cy + int(N * 0.335))
    left = (cx - int(N * 0.205), cy - int(N * 0.015))
    right = (cx + int(N * 0.205), cy - int(N * 0.035))
    upper_l = (cx - int(N * 0.125), cy - int(N * 0.115))
    upper_r = (cx + int(N * 0.135), cy - int(N * 0.12))
    lower = (cx + int(N * 0.07), cy + int(N * 0.17))
    facets = [
        ((top_pt, upper_l, left), (131, 247, 250, 255)),
        ((top_pt, upper_r, upper_l), (195, 252, 255, 255)),
        ((top_pt, right, upper_r), (64, 204, 226, 255)),
        ((upper_l, upper_r, lower), (86, 226, 235, 255)),
        ((left, upper_l, lower), (41, 150, 183, 255)),
        ((upper_r, right, lower), (33, 115, 163, 255)),
        ((left, lower, bottom_pt), (27, 91, 142, 255)),
        ((right, bottom_pt, lower), (19, 65, 119, 255)),
    ]
    crystal = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    cd = ImageDraw.Draw(crystal)
    for pts, col in facets:
        cd.polygon(pts, fill=col)
    # Bright facet edges and a small warm core.
    cd.line([top_pt, left, lower, upper_l, top_pt], fill=(214, 255, 255, 220), width=4 * SS, joint="curve")
    cd.line([top_pt, right, bottom_pt], fill=(142, 242, 252, 170), width=4 * SS, joint="curve")
    glow2 = crystal.filter(ImageFilter.GaussianBlur(22 * SS))
    img = Image.alpha_composite(img, glow2)
    img = Image.alpha_composite(img, crystal)
    # Gold sparkle.
    d = ImageDraw.Draw(img)
    sx, sy, sr = int(N * 0.80), int(N * 0.27), int(N * 0.047)
    d.polygon([(sx, sy - sr), (sx + sr * 0.28, sy - sr * 0.28), (sx + sr, sy), (sx + sr * 0.28, sy + sr * 0.28),
               (sx, sy + sr), (sx - sr * 0.28, sy + sr * 0.28), (sx - sr, sy), (sx - sr * 0.28, sy - sr * 0.28)], fill=(255, 226, 151, 255))
    img = img.resize((S, S), Image.Resampling.LANCZOS).convert("RGB")
    OUT.parent.mkdir(parents=True, exist_ok=True)
    img.save(OUT, optimize=True)
    print(f"wrote {OUT.relative_to(ROOT)} ({OUT.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
