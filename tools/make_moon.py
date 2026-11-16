# SPDX-License-Identifier: Apache-2.0
"""Makes Midgard's own moon picture (CC0): assets/third_party/images/midgard/moon.png.

    python tools/make_moon.py

A full moon, 256 pixels across, see-through round it: a pale grey ball with darker "seas"
(soft blotches of a few sizes), craters (dark floors with a lit rim on one side and a shadow on
the other, a few with bright rays), and fine speckle. Only Pillow; the same picture every run.
"""
import math
import random
from pathlib import Path

from PIL import Image

SIZE = 256
RADIUS = 124.0


def main() -> None:
    rng = random.Random(1969)
    c = (SIZE - 1) / 2.0
    shade = [[0.0] * SIZE for _ in range(SIZE)]
    # The seas: soft dark blotches.
    seas = [(rng.uniform(-0.55, 0.55), rng.uniform(-0.55, 0.45), rng.uniform(0.14, 0.34),
             rng.uniform(0.16, 0.26)) for _ in range(8)]
    # Craters: (x, y, radius, depth), in units of the moon's radius.
    craters = [(rng.uniform(-0.95, 0.95), rng.uniform(-0.95, 0.95),
                rng.choice((0.012, 0.015, 0.02, 0.02, 0.025, 0.03, 0.04, 0.06, 0.09)) *
                rng.uniform(0.7, 1.3), rng.uniform(0.03, 0.08)) for _ in range(140)]
    rays = craters[:2]
    for y in range(SIZE):
        for x in range(SIZE):
            u, v = (x - c) / RADIUS, (y - c) / RADIUS
            if u * u + v * v > 1.0:
                continue
            s = 0.78
            for sx, sy, sr, depth in seas:
                d = math.hypot(u - sx, v - sy) / sr
                s -= depth * math.exp(-d * d * 1.6)
            for cx, cy, cr, depth in craters:
                dx, dy = u - cx, v - cy
                d = math.hypot(dx, dy) / cr
                if d < 1.0:
                    s -= depth * (1.0 - d * d)  # the floor
                    s += 0.06 * (dx - dy) / cr * d * d  # (lit from the upper left)
                elif d < 1.3:
                    s += 0.04 * (1.3 - d) / 0.3  # the rim
            for cx, cy, cr, _depth in rays:  # bright streaks out from two young craters
                dx, dy = u - cx, v - cy
                d = math.hypot(dx, dy)
                if cr < d < 0.9:
                    a = math.atan2(dy, dx)
                    s += 0.05 * max(0.0, math.cos(a * 7.0)) ** 8 * (1.0 - d / 0.9)
            s += rng.uniform(-0.025, 0.025)
            shade[y][x] = max(0.0, min(1.0, s))
    image = Image.new("RGBA", (SIZE, SIZE))
    pixels = image.load()
    for y in range(SIZE):
        for x in range(SIZE):
            u, v = (x - c) / RADIUS, (y - c) / RADIUS
            r = math.hypot(u, v)
            alpha = max(0.0, min(1.0, (1.0 - r) * RADIUS + 0.5))  # (a smooth edge)
            g = shade[y][x]
            pixels[x, y] = (round(g * 255 * 0.99), round(g * 255 * 0.97), round(g * 255 * 0.93),
                            round(alpha * 255))
    target = Path(__file__).resolve().parents[1] / "assets" / "third_party" / "images" / \
        "midgard" / "moon.png"
    target.parent.mkdir(parents=True, exist_ok=True)
    image.save(target, optimize=True)
    print(f"wrote {target}")


if __name__ == "__main__":
    main()
