#!/usr/bin/env python3
"""Rasterize the host's DejaVu fonts so the launcher needs only SDL at runtime."""

import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

parser = argparse.ArgumentParser()
parser.add_argument("output", type=Path)
parser.add_argument("--fonts", type=Path, default=Path("/usr/share/fonts/truetype/dejavu"))
args = parser.parse_args()
args.output.mkdir(parents=True, exist_ok=True)
styles = {"mono": ("DejaVuSansMono", 14), "small": ("DejaVuSans", 15),
          "body": ("DejaVuSans", 20), "label": ("DejaVuSans-Bold", 16),
          "section": ("DejaVuSans-Bold", 32), "hero": ("DejaVuSans-Bold", 67)}
for name, (face, size) in styles.items():
    font = ImageFont.truetype(str(args.fonts / f"{face}.ttf"), size)
    cell = size + 8
    baseline = font.getmetrics()[0]
    atlas = Image.new("L", (16 * cell, 6 * cell))
    draw = ImageDraw.Draw(atlas)
    advances = []
    for index in range(95):
        char = chr(index + 32)
        x, y = index % 16 * cell, index // 16 * cell
        draw.text((x + 2, y + baseline), char, fill=255, font=font, anchor="ls")
        advances.append(str(round(font.getlength(char))))
    atlas.save(args.output / f"{name}.bmp")
    (args.output / f"{name}.txt").write_text(f"{cell}\n" + " ".join(advances) + "\n")
