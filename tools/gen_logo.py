#!/usr/bin/env python3
"""Generate the Nowcast logo and tray icons.

The mark is an "on air" broadcast signal: a coral source dot with three
signal arcs on a deep-navy rounded tile. SVG sources are written next to the
rendered PNGs (PNG is what Qt bundles; rsvg-convert does the rasterizing).
"""
import os
import shutil
import subprocess
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "assets"))

BG = "#10161F"
FG = "#F4F7FB"
DOT = "#FF6B5A"
MUTED = "#8892A0"


def mark_svg(bg=BG, fg=FG, dot=DOT, slash=False, size=256, rounded=256):
    rx = int(size * 58 / 256) if rounded else 0
    slash_svg = ""
    if slash:
        slash_svg = (
            f'<path d="M 72 190 L 190 66" stroke="{DOT}" stroke-width="20" '
            f'stroke-linecap="round"/>'
        )
    return f"""<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 256 256">
  <rect width="256" height="256" rx="{rx}" fill="{bg}"/>
  <g fill="none" stroke-linecap="round">
    <path d="M 111 139 A 56 56 0 0 1 173 121" stroke="{fg}" stroke-width="18"/>
    <path d="M 97 111 A 96 96 0 0 1 201 82" stroke="{fg}" stroke-width="18" opacity="0.78"/>
    <path d="M 83 83 A 136 136 0 0 1 229 44" stroke="{fg}" stroke-width="18" opacity="0.5"/>
  </g>
  <circle cx="82" cy="168" r="24" fill="{dot}"/>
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
    idle = mark_svg(fg=MUTED, dot=MUTED)
    off = mark_svg(fg=MUTED, dot=MUTED, slash=True)
    for name, svg in (("tray-active", active), ("tray-idle", idle), ("tray-off", off)):
        open(os.path.join(ROOT, name + ".svg"), "w").write(svg)
        render(svg, os.path.join(ROOT, name + ".png"), 64)
    print("logo + tray icons written to", ROOT)


if __name__ == "__main__":
    main()
