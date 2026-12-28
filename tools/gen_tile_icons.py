#!/usr/bin/env python3
"""Generate the small coloured sidebar tile icons (32x32 PNG, supersampled).

Each icon is a rounded coloured tile with a white glyph, similar in weight to
the small coloured icons used by native task apps.
"""
import math
import os

from PIL import Image, ImageDraw

OUT = os.path.join(os.path.dirname(__file__), "..", "assets", "icons")
S = 4          # supersample factor
SIZE = 32
W = SIZE * S

COLORS = {
    "nowplaying": "#3B82F6",
    "appearance": "#AF52DE",
    "discord": "#5865F2",
    "players": "#30B0C7",
    "metadata": "#FF9500",
    "services": "#34C759",
    "statistics": "#FF375F",
    "general": "#8E8E93",
    "advanced": "#6B7280",
    "language": "#5E5CE6",
    "about": "#A0A4AB",
}
WHITE = (255, 255, 255, 255)


def p(x):
    return int(round(x * S))


def box(x0, y0, x1, y1):
    return [p(x0), p(y0), p(x1), p(y1)]


def tile(d, color):
    d.rounded_rectangle(box(0, 0, SIZE, SIZE), radius=p(7), fill=color)


def nowplaying(d):
    d.polygon([(p(12.5), p(9)), (p(23), p(16)), (p(12.5), p(23))], fill=WHITE)


def appearance(d):
    pts = [(16, 7.5), (18.6, 13.4), (24.5, 16), (18.6, 18.6), (16, 24.5),
           (13.4, 18.6), (7.5, 16), (13.4, 13.4)]
    d.polygon([(p(x), p(y)) for x, y in pts], fill=WHITE)


def discord(d):
    d.rounded_rectangle(box(7.5, 8.5, 24.5, 20.5), radius=p(4.5), fill=WHITE)
    d.polygon([(p(11), p(19)), (p(11), p(25)), (p(17), p(19))], fill=WHITE)
    for cx in (12.8, 19.2):
        d.ellipse(box(cx - 1.4, 13.0, cx + 1.4, 15.8), fill=COLORS["discord"])


def players(d):
    d.arc(box(8.0, 7.0, 24.0, 23.0), start=200, end=340, fill=WHITE, width=p(2.6))
    d.rounded_rectangle(box(7.6, 15.2, 12.0, 23.0), radius=p(2), fill=WHITE)
    d.rounded_rectangle(box(20.0, 15.2, 24.4, 23.0), radius=p(2), fill=WHITE)


def metadata(d):
    # diagonal pencil: pointed tip at bottom-left, flat end top-right
    tx, ty = 7.6, 24.4
    cx, cy = 21.4, 10.6
    dx, dy = 0.7071, -0.7071
    px, py = 0.7071, 0.7071
    w = 2.35
    sh = 4.6
    pts = [
        (tx, ty),
        (tx + dx * sh + px * w, ty + dy * sh + py * w),
        (cx + px * w, cy + py * w),
        (cx - px * w, cy - py * w),
        (tx + dx * sh - px * w, ty + dy * sh - py * w),
    ]
    d.polygon([(p(x), p(y)) for x, y in pts], fill=WHITE)


def services(d):
    d.ellipse(box(7.5, 14.5, 16.5, 23.5), fill=WHITE)
    d.ellipse(box(12.0, 10.5, 22.5, 21.0), fill=WHITE)
    d.ellipse(box(18.0, 14.0, 25.5, 21.5), fill=WHITE)
    d.rounded_rectangle(box(10.5, 17.5, 22.0, 23.5), radius=p(2), fill=WHITE)


def statistics(d):
    for x, top in ((8, 17), (14, 11), (20, 7)):
        d.rounded_rectangle(box(x, top, x + 4, 25), radius=p(1.4), fill=WHITE)


def general(d):
    for y, knob in ((10, 12.5), (16, 20), (22, 14.5)):
        d.line([p(7), p(y), p(25), p(y)], fill=WHITE, width=p(2.0))
        d.ellipse(box(knob - 2.8, y - 2.8, knob + 2.8, y + 2.8), fill=WHITE)
        d.ellipse(box(knob - 1.3, y - 1.3, knob + 1.3, y + 1.3), fill=COLORS["general"])


def advanced(d):
    pts = [(18.2, 7), (10.2, 17.6), (15.4, 17.6), (13.8, 25), (21.8, 14.4), (16.6, 14.4)]
    d.polygon([(p(x), p(y)) for x, y in pts], fill=WHITE)


def language(d):
    d.ellipse(box(7.5, 7.5, 24.5, 24.5), outline=WHITE, width=p(2.2))
    d.ellipse(box(12.0, 7.5, 20.0, 24.5), outline=WHITE, width=p(2.0))
    d.line([p(8.5), p(16), p(23.5), p(16)], fill=WHITE, width=p(2.0))


def about(d):
    d.ellipse(box(13.6, 8.2, 18.4, 13.0), fill=WHITE)
    d.rounded_rectangle(box(14.6, 14.6, 17.4, 23.8), radius=p(1.4), fill=WHITE)


GLYPHS = {
    "nowplaying": nowplaying,
    "appearance": appearance,
    "discord": discord,
    "players": players,
    "metadata": metadata,
    "services": services,
    "statistics": statistics,
    "general": general,
    "advanced": advanced,
    "language": language,
    "about": about,
}


def main():
    os.makedirs(OUT, exist_ok=True)
    for name, color in COLORS.items():
        img = Image.new("RGBA", (W, W), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        tile(d, color)
        GLYPHS[name](d)
        img = img.resize((SIZE, SIZE), Image.LANCZOS)
        img.save(os.path.join(OUT, f"tile-{name}.png"), optimize=True)
    print("tile icons written to", OUT)


if __name__ == "__main__":
    main()
