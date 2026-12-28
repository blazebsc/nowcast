#!/usr/bin/env python3
"""Generate all PNG icons for the rebuild from vector primitives.

Qt's SVG imageformat/iconengine plugins are absent in this deployment
(silently), so QSS `image: url(...svg)` and QIcon(svg) render nothing.
PNG support is built into QtGui unconditionally.

4x supersampled rasterization: shapes are polylines (stroke) or filled
circles; box-downsample for anti-aliasing. All coordinates are in final
size units.
"""
import struct, zlib, math, os

OUT = os.path.join(os.path.dirname(__file__), '..', 'assets')


def dist_seg(px, py, ax, ay, bx, by):
    vx, vy = bx - ax, by - ay
    wx, wy = px - ax, py - ay
    L2 = vx * vx + vy * vy
    if L2 == 0:
        return math.hypot(wx, wy)
    t = max(0.0, min(1.0, (wx * vx + wy * vy) / L2))
    return math.hypot(px - (ax + t * vx), py - (ay + t * vy))


def arc_points(cx, cy, r, a0, a1, segments=24):
    pts = []
    for i in range(segments + 1):
        a = math.radians(a0 + (a1 - a0) * i / segments)
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


def circle_points(cx, cy, r, segments=48):
    return arc_points(cx, cy, r, 0, 360)


def render_alpha(size, shapes, ss=4):
    """rasterize shapes into a size x size alpha grid (coords in final units)"""
    S = size * ss
    alpha = [[0] * S for _ in range(S)]
    for shape in shapes:
        kind = shape[0]
        if kind == 'poly':
            _, pts, thickness = shape
            for y in range(S):
                fy = (y + .5) / ss
                for x in range(S):
                    fx = (x + .5) / ss
                    d = min(dist_seg(fx, fy, pts[i][0], pts[i][1],
                                     pts[i + 1][0], pts[i + 1][1])
                            for i in range(len(pts) - 1))
                    if d < thickness / 2:
                        alpha[y][x] = 255
        elif kind == 'circle':
            _, cx, cy, r = shape
            for y in range(S):
                fy = (y + .5) / ss
                for x in range(S):
                    fx = (x + .5) / ss
                    if math.hypot(fx - cx, fy - cy) <= r:
                        alpha[y][x] = 255
    return alpha


def downsample(size, alpha, ss=4):
    out = [[None] * size for _ in range(size)]
    for y in range(size):
        for x in range(size):
            a = 0
            for dy in range(ss):
                for dx in range(ss):
                    a += alpha[y * ss + dy][x * ss + dx]
            out[y][x] = (0, 0, 0, a // (ss * ss))
    return out


def write_png(size, pixels, path):
    def chunk(t, d):
        c = struct.pack('>I', len(d)) + t + d
        return c + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    raw = b''
    for y in range(size):
        raw += b'\x00'
        for (r, g, b, a) in pixels[y]:
            raw += bytes((r, g, b, a))
    png = (b'\x89PNG\r\n\x1a\n'
           + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 6, 0, 0, 0))
           + chunk(b'IDAT', zlib.compress(raw))
           + chunk(b'IEND', b''))
    open(path, 'wb').write(png)


def tinted(size, shapes, rgb, path, ss=4):
    alpha = render_alpha(size, shapes, ss)
    px = downsample(size, alpha, ss)
    for y in range(size):
        for x in range(size):
            r, g, b, a = px[y][x]
            px[y][x] = (rgb[0], rgb[1], rgb[2], a)
    write_png(size, px, path)


def overlay(base_px, size, shapes, rgb, ss=4):
    alpha = render_alpha(size, shapes, ss)
    px = downsample(size, alpha, ss)
    for y in range(size):
        for x in range(size):
            r, g, b, a = px[y][x]
            if a > 60:
                base_px[y][x] = (rgb[0], rgb[1], rgb[2], 255 if a > 200 else a)


# ---- palette ----
GRAY = (154, 154, 154)      # #9A9A9A sidebar glyphs
DARK = (16, 32, 43)         # #10202B tick on accent
CHEV = (142, 142, 142)      # #8E8E8E chevrons
GREEN = (35, 165, 90)
GRAYI = (128, 132, 143)
RED = (242, 63, 67)
WHITE = (255, 255, 255)

# ---- QSS images ----
tinted(18, [('poly', [(4.2, 9.5), (7.4, 12.6), (13.6, 5.2)], 2.4)],
       DARK, os.path.join(OUT, 'check.png'))
tinted(10, [('poly', [(2.4, 3.6), (5.0, 6.4), (7.6, 3.6)], 1.7)],
       CHEV, os.path.join(OUT, 'chevron-down.png'))
tinted(10, [('poly', [(2.4, 6.4), (5.0, 3.6), (7.6, 6.4)], 1.7)],
       CHEV, os.path.join(OUT, 'chevron-up.png'))

# ---- tray icons 64x64: colored disc + white note ----
def tray(color, path, slash=False):
    note = [('poly', [(26, 42), (26, 22), (40, 19), (40, 38)], 3.5),
            ('circle', 23, 43, 4.6), ('circle', 37, 39, 4.6)]
    px = downsample(64, render_alpha(64, [('circle', 32, 32, 28.5)]))
    for y in range(64):
        for x in range(64):
            r, g, b, a = px[y][x]
            if a:
                px[y][x] = (color[0], color[1], color[2], a)
    overlay(px, 64, note, WHITE)
    if slash:
        overlay(px, 64, [('poly', [(16, 50), (48, 14)], 5.5)], WHITE)
    write_png(64, px, path)

tray(GREEN, os.path.join(OUT, 'tray-active.png'))
tray(GRAYI, os.path.join(OUT, 'tray-idle.png'))
tray(RED, os.path.join(OUT, 'tray-off.png'), slash=True)

# ---- sidebar category icons 16x16 ----
def cat(name, shapes):
    tinted(16, shapes, GRAY, os.path.join(OUT, f'cat-{name}.png'))

cat('welcome', [
    ('poly', [(2.2, 7.6), (8, 2.2), (13.8, 7.6)], 1.5),
    ('poly', [(4.2, 7), (4.2, 13.4), (11.8, 13.4), (11.8, 7)], 1.5)])
cat('general', [
    ('poly', [(2.5, 4.5), (13.5, 4.5)], 1.5), ('circle', 10.5, 4.5, 1.8),
    ('poly', [(2.5, 8), (13.5, 8)], 1.5), ('circle', 5.5, 8, 1.8),
    ('poly', [(2.5, 11.5), (13.5, 11.5)], 1.5), ('circle', 9, 11.5, 1.8)])
cat('appearance', [
    ('poly', arc_points(8, 8, 5.8, 90, 270), 1.5),
    ('poly', arc_points(8, 8, 5.8, -90, 90), 1.5),
    ('poly', [(8, 2.2), (8, 13.8)], 1.5)])
cat('discord', [
    ('poly', [(3, 5.5), (3, 9.5), (5.5, 11.5), (6.5, 11.5), (6.5, 13.2),
              (9.5, 11.5), (11, 11.5), (13, 9.5), (13, 5.5), (11, 3.2),
              (5, 3.2), (3, 5.5)], 1.4),
    ('circle', 6, 7.5, 1.1), ('circle', 10, 7.5, 1.1)])
cat('services', [
    ('poly', arc_points(5, 9.5, 3.2, 180, 320) + arc_points(9.5, 8, 4.2, 210, 350) +
             [(13.5, 10), (12, 11)], 1.5),
    ('poly', [(4, 11.5), (11.5, 11.5)], 1.5)])
cat('metadata', [
    ('poly', [(3, 3), (8.2, 3), (13, 7.8), (7.8, 13), (3, 8.2), (3, 3)], 1.5),
    ('circle', 6, 6, 1.0)])
cat('players', [
    ('poly', [(6.2, 11.5), (6.2, 3.5), (12.2, 2.6), (12.2, 10.6)], 1.5),
    ('circle', 4.8, 11.6, 1.8), ('circle', 10.8, 10.7, 1.8)])
cat('advanced', [
    ('poly', arc_points(9.5, 6.5, 3.4, 30, 320) + [(6.2, 9.2), (3.2, 12.2),
                                                   (2, 11), (5, 8)], 1.5),
    ('poly', [(2.5, 12.8), (4.2, 11.1)], 1.5)])
cat('language', [
    ('poly', circle_points(8, 8, 5.8), 1.4),
    ('poly', [(2.2, 8), (13.8, 8)], 1.4),
    ('poly', arc_points(8, 8, 5.8, 250, 290), 1.4),
    ('poly', arc_points(8, 8, 2.9, 270, 90), 1.4),
    ('poly', arc_points(8, 8, 2.9, 90, 270), 1.4)])

n = len([f for f in os.listdir(OUT) if f.endswith('.png')])
print("icons generated:", n, "png files")
