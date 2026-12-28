#!/usr/bin/env python3
"""Generate the Nowcast logo and tray icons.

The mark is a lowercase bold "n" with a square full stop on a warm ink tile:
"nowcast." SVG sources are written next to the rendered PNGs; rsvg-convert
does the rasterizing.
"""
import os
import shutil
import subprocess
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "assets"))

INK = "#171614"
PAPER = "#F1EDE4"
ACCENT = "#EF5B34"
MUTED = "#8A8376"
FONT = "Noto Sans, DejaVu Sans, Liberation Sans, sans-serif"


def mark_svg(tile=INK, letter=PAPER, dot=ACCENT, slash=False, size=256):
    rx = int(size * 24 / 256)
    slash_svg = ""
    if slash:
        slash_svg = (
            f'<path d="M 56 198 L 200 58" stroke="{ACCENT}" stroke-width="20" '
            f'stroke-linecap="square"/>'
        )
    return f"""<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 256 256">
  <rect width="256" height="256" rx="{rx}" fill="{tile}"/>
  <text x="42" y="190" font-family="{FONT}" font-weight="900" font-size="190" fill="{letter}">n</text>
  <rect x="168" y="162" width="40" height="40" rx="3" fill="{dot}"/>
  {slash_svg}
</svg>
"""


def render(svg_text, out_path, size):
    exe = shutil.which("rsvg-convert")
    if not exe:
        raise SystemExit("rsvg-convert is required to rasterize the logo")
    with tempfile.NamedTemporaryFile("w", suffix=".svg", delete=False) as f:
        f.write(svg_text)
        tmp = f.name
    try:
        subprocess.run([exe, "-w", str(size), "-h", str(size), tmp, "-o", out_path], check=True)
    finally:
        os.unlink(tmp)


def main():
    icon_svg = mark_svg()
    open(os.path.join(ROOT, "app-icon.svg"), "w").write(icon_svg)
    render(icon_svg, os.path.join(ROOT, "app-icon.png"), 256)

    active = mark_svg()
    idle = mark_svg(letter=MUTED, dot=MUTED)
    off = mark_svg(letter=MUTED, dot=MUTED, slash=True)
    for name, svg in (("tray-active", active), ("tray-idle", idle), ("tray-off", off)):
        open(os.path.join(ROOT, name + ".svg"), "w").write(svg)
        render(svg, os.path.join(ROOT, name + ".png"), 64)
    print("logo + tray icons written to", ROOT)


if __name__ == "__main__":
    main()
