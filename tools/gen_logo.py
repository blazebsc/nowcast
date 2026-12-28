#!/usr/bin/env python3
"""Generate the Nowcast app icon and tray icons.

Mark: a rounded four-point signal star on a blue app tile. SVG sources are
written next to the rendered PNGs; rsvg-convert does the rasterizing.
"""
import os
import shutil
import subprocess
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "assets"))

STAR_PATH = (
    "M22.833 10.117L16.937 7.24c-.07-.035-.106-.106-.142-.177l-2.912-5.896"
    "c-.498-1.03-1.776-1.457-2.807-.96a2.09 2.09 0 0 0-.959.96L7.205 7.063"
    "a.81.81 0 0 1-.142.177l-5.896 2.913c-1.03.497-1.457 1.776-.96 2.806"
    "a2.1 2.1 0 0 0 .96.96l5.896 2.876c.07.036.106.107.142.142l2.948 5.896"
    "c.497 1.03 1.776 1.457 2.806.96a2.09 2.09 0 0 0 .959-.96l2.877-5.896"
    "c.036-.07.107-.142.142-.142l5.896-2.912c1.03-.498 1.457-1.776.96-2.806"
    "-.178-.427-.533-.746-.96-.96zm-4.368.427l-2.735 2.38c-.533.497-.924 1.136"
    "-1.066 1.847l-.71 3.551c-.036.143-.178.25-.32.214-.071 0-.107-.036-.142"
    "-.107l-2.38-2.735c-.497-.533-1.137-.923-1.847-1.066l-3.552-.71"
    "c-.142-.035-.249-.178-.213-.32 0-.07.035-.106.106-.142l2.735-2.38"
    "c.533-.497.924-1.136 1.066-1.847l.71-3.551c.036-.143.178-.25.32-.214"
    "a.27.27 0 0 1 .142.071l2.38 2.735c.497.533 1.137.924 1.847 1.066"
    "l3.552.71c.142.036.249.178.213.32a.38.38 0 0 1-.106.178z"
)


def mark_svg(top, bottom, mark="#FFFFFF", slash=False, size=256):
    rx = int(size * 58 / 256)
    slash_svg = ""
    if slash:
        slash_svg = (
            '<path d="M 66 192 L 190 68" stroke="#FFFFFF" stroke-width="20" '
            'stroke-linecap="round"/>'
        )
    return f"""<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 256 256">
  <defs>
    <linearGradient id="g" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="{top}"/>
      <stop offset="1" stop-color="{bottom}"/>
    </linearGradient>
  </defs>
  <rect width="256" height="256" rx="{rx}" fill="url(#g)"/>
  <g transform="translate(44 44) scale(7)" fill="{mark}">
    <path d="{STAR_PATH}"/>
  </g>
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
    icon_svg = mark_svg("#54A8FF", "#2472F0")
    open(os.path.join(ROOT, "app-icon.svg"), "w").write(icon_svg)
    render(icon_svg, os.path.join(ROOT, "app-icon.png"), 256)

    active = mark_svg("#54A8FF", "#2472F0")
    idle = mark_svg("#B4B7BE", "#9C9FA7")
    off = mark_svg("#B4B7BE", "#9C9FA7", slash=True)
    for name, svg in (("tray-active", active), ("tray-idle", idle), ("tray-off", off)):
        open(os.path.join(ROOT, name + ".svg"), "w").write(svg)
        render(svg, os.path.join(ROOT, name + ".png"), 64)
    print("logo + tray icons written to", ROOT)


if __name__ == "__main__":
    main()
