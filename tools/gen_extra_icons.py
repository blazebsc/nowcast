#!/usr/bin/env python3
"""Generate the extra sidebar glyphs (Now Playing, Statistics, About) as
40x40 PNGs in the normal and accent variants. Same lightweight supersampled
polyline rasterizer as tools/gen_icons.py."""
import math
import os
import struct
import zlib

OUT = os.path.join(os.path.dirname(__file__), "..", "assets", "icons")
SIZE = 40
SS = 4
VIEW = 24.0


def scale(pts):
    k = SIZE / VIEW
    return [(x * k, y * k) for (x, y) in pts]


def arc(cx, cy, r, a0, a1, n=28):
    return [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
             cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]


def circle(cx, cy, r, n=48):
    return arc(cx, cy, r, 0, 360, n)


def dist_seg(px, py, ax, ay, bx, by):
    vx, vy = bx - ax, by - ay
    wx, wy = px - ax, py - ay
    l2 = vx * vx + vy * vy
    if l2 == 0:
        return math.hypot(wx, wy)
    t = max(0.0, min(1.0, (wx * vx + wy * vy) / l2))
    return math.hypot(px - (ax + t * vx), py - (ay + t * vy))


def render(shapes):
    """shapes: ('poly', pts, width) or ('circle', cx, cy, r) in view-box units."""
    S = SIZE * SS
    grid = [[0] * S for _ in range(S)]
    k = SIZE / VIEW
    for shape in shapes:
        if shape[0] == "poly":
            pts = [(x * k, y * k) for (x, y) in shape[1]]
            half = shape[2] * k / 2
            for y in range(S):
                fy = (y + .5) / SS
                for x in range(S):
                    fx = (x + .5) / SS
                    d = min(dist_seg(fx, fy, pts[i][0], pts[i][1],
                                     pts[i + 1][0], pts[i + 1][1])
                            for i in range(len(pts) - 1))
                    if d < half:
                        grid[y][x] = 255
        elif shape[0] == "circle":
            cx, cy, r = shape[1] * k, shape[2] * k, shape[3] * k
            for y in range(S):
                fy = (y + .5) / SS
                for x in range(S):
                    fx = (x + .5) / SS
                    if math.hypot(fx - cx, fy - cy) <= r:
                        grid[y][x] = 255
    return grid


def write_png(rgb, grid, path):
    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    raw = b""
    for y in range(SIZE):
        raw += b"\x00"
        for x in range(SIZE):
            a = 0
            for dy in range(SS):
                for dx in range(SS):
                    a += grid[y * SS + dy][x * SS + dx]
            raw += bytes((rgb[0], rgb[1], rgb[2], a // (SS * SS)))
    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw))
           + chunk(b"IEND", b""))
    open(path, "wb").write(png)


GLYPHS = {
    # headphones
    "nowplaying": [
        ("poly", arc(12, 13.5, 6.6, 195, 345), 2.0),
        ("poly", [(5.4, 13.2), (5.4, 17.0)], 3.4),
        ("poly", [(18.6, 13.2), (18.6, 17.0)], 3.4),
    ],
    # bar chart
    "statistics": [
        ("poly", [(4, 19.8), (20, 19.8)], 1.8),
        ("poly", [(8, 18.6), (8, 13.5)], 2.6),
        ("poly", [(12, 18.6), (12, 8.5)], 2.6),
        ("poly", [(16, 18.6), (16, 4.5)], 2.6),
    ],
    # info
    "about": [
        ("poly", circle(12, 12, 8.2), 1.8),
        ("circle", 12, 7.9, 1.25),
        ("poly", [(12, 10.9), (12, 16.6)], 2.2),
    ],
}


def main():
    variants = {"": (142, 142, 150), "-a": (158, 218, 254)}
    for name, shapes in GLYPHS.items():
        grid = render(shapes)
        for suffix, rgb in variants.items():
            path = os.path.join(OUT, f"icon-{name}{suffix}.png")
            write_png(rgb, grid, path)
            print("wrote", os.path.relpath(path))


if __name__ == "__main__":
    main()
