#!/usr/bin/env python3
"""Generate the EchoDock YouTube thumbnail (1280x720)."""
from __future__ import annotations

import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

W, H = 1280, 720
BG = (13, 17, 23)
PANEL = (22, 27, 34)
BORDER = (48, 54, 61)
TEXT = (240, 246, 252)
DIM = (139, 148, 158)
GREEN = (126, 231, 135)
CYAN = (121, 192, 255)
YELLOW = (227, 179, 65)
RED = (255, 123, 114)

SANS = "/System/Library/Fonts/HelveticaNeue.ttc"
MONO = "/System/Library/Fonts/Menlo.ttc"


def sans(size: int, bold: bool = False) -> ImageFont.FreeTypeFont:
    return ImageFont.truetype(SANS, size, index=1 if bold else 0)


def mono(size: int, bold: bool = False) -> ImageFont.FreeTypeFont:
    return ImageFont.truetype(MONO, size, index=1 if bold else 0)


def main(out: Path) -> None:
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)

    # subtle grid
    for x in range(0, W, 40):
        d.line([(x, 0), (x, H)], fill=(18, 23, 30))
    for y in range(0, H, 40):
        d.line([(0, y), (W, y)], fill=(18, 23, 30))

    d.text((64, 56), "QNX GLOBAL HACKATHON 2026  ·  ROBOTICS & MEDICAL",
           font=sans(17, True), fill=CYAN)
    d.text((64, 112), "EchoDock", font=sans(112, True), fill=TEXT)
    d.text((68, 248), "Robotic ultrasound that cannot", font=sans(34), fill=(201, 209, 217))
    d.text((68, 290), "outrun its own safety supervisor.", font=sans(34), fill=(201, 209, 217))

    chips = [
        ("1 kHz", "force control", CYAN),
        ("6.0 N", "contact hold", YELLOW),
        ("10 ms", "safe retract", RED),
    ]
    for i, (big, small, color) in enumerate(chips):
        x = 68 + i * 205
        d.rounded_rectangle([x, 380, x + 185, 480], 10, fill=PANEL, outline=BORDER, width=1)
        d.text((x + 18, 398), big, font=sans(36, True), fill=color)
        d.text((x + 18, 448), small, font=sans(16), fill=DIM)

    # terminal card
    x0, y0, x1, y1 = 700, 150, 1216, 552
    d.rounded_rectangle([x0, y0, x1, y1], 12, fill=PANEL, outline=BORDER, width=1)
    d.rounded_rectangle([x0, y0, x1, y0 + 38], 12, fill=(30, 36, 45))
    for i, c in enumerate([(255, 95, 86), (255, 189, 46), (39, 201, 63)]):
        cx = x0 + 18 + i * 20
        d.ellipse([cx, y0 + 13, cx + 12, y0 + 25], fill=c)
    d.text((x0 + 92, y0 + 10), "echodockctl status", font=mono(15), fill=DIM)

    rows = [
        ("probe", "force 6.014 N   x 10.98 mm", TEXT),
        ("scan", "vessel LOCKED   q 0.99", CYAN),
        ("safety", "OK   permit 1", GREEN),
        ("watchdog", "RETRACT   11 ms", RED),
        ("overruns", "driver 0", GREEN),
    ]
    y = y0 + 70
    for label, value, color in rows:
        d.text((x0 + 24, y), label, font=mono(17, True), fill=DIM)
        d.text((x0 + 134, y), value, font=mono(17), fill=color)
        y += 58

    d.line([(x0 + 24, y + 4), (x1 - 24, y + 4)], fill=BORDER, width=1)
    d.text((x0 + 24, y + 24), "QNX 8.0  ·  aarch64le  ·  QEMU", font=mono(15), fill=TEXT)
    d.text((x0 + 24, y + 52), "2556 host assertions  ·  MIT", font=mono(15), fill=DIM)

    d.text((64, 620), "github.com/tejuas98/echodock", font=sans(26, True), fill=GREEN)
    d.text((64, 662), "Research prototype - not a medical device", font=sans(15), fill=DIM)

    img.save(out)
    print(f"wrote {out}")


if __name__ == "__main__":
    main(Path(sys.argv[1] if len(sys.argv) > 1 else "thumbnail.png"))
