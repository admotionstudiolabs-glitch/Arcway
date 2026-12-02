#!/usr/bin/env python3
"""Render Arcway's contour wallpaper and app illustrations."""

from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

ASSETS = Path(__file__).resolve().parents[1] / "assets"
WIDTH, HEIGHT = 1280, 720
TILE_SIZE = 182
rng = np.random.default_rng(42)


def gradient(shape, dark, light, strength):
    pixels = np.array(dark) + strength[..., None] * (np.array(light) - dark)
    pixels += rng.normal(0, 0.65, (*shape, 1))
    return Image.fromarray(np.uint8(np.clip(pixels, 0, 255)))


def overlay(image, artwork):
    return Image.alpha_composite(image.convert("RGBA"), artwork).convert("RGB")


y, x = np.mgrid[:HEIGHT, :WIDTH]
light = np.exp(-((x - 1130) / 680) ** 2 - ((y - 110) / 580) ** 2)
wallpaper = gradient((HEIGHT, WIDTH), (8, 17, 15), (24, 45, 36), light)
artwork = Image.new("RGBA", wallpaper.size)
pen = ImageDraw.Draw(artwork)
for contour in range(25):
    points = []
    for px in range(450, WIDTH + 12, 7):
        t = (px - 450) / (WIDTH - 450)
        ridge = 44 + 42 * np.sin(9 * t + contour * 0.085) + 152 * t
        points.append((px, ridge + contour * (20 + 3 * t)))
    pen.line(points, fill=(123, 171, 141, max(6, 27 - contour // 2)), width=1)
overlay(wallpaper, artwork).save(ASSETS / "sky.bmp")

palettes = [
    ((14, 37, 31), (54, 102, 78), (152, 213, 166)),
    ((36, 33, 21), (104, 85, 48), (225, 185, 115)),
    ((18, 32, 41), (53, 100, 126), (136, 203, 228)),
    ((39, 26, 38), (97, 61, 94), (214, 154, 212)),
    ((21, 35, 33), (61, 96, 93), (144, 206, 192)),
    ((46, 29, 25), (116, 65, 50), (228, 152, 127)),
]
ty, tx = np.mgrid[:TILE_SIZE, :TILE_SIZE]
for index, (dark, light, accent) in enumerate(palettes):
    strength = np.exp(-((tx - 148) / 123) ** 2 - ((ty - 24) / 154) ** 2)
    tile = gradient((TILE_SIZE, TILE_SIZE), dark, light, strength)
    artwork = Image.new("RGBA", tile.size)
    pen = ImageDraw.Draw(artwork)
    for band in range(9):
        offset = band * 14
        ridge = 97 + ((index * 27) % 71)
        pen.line((ridge + offset, -8, 68 + offset, 82, 106 + offset, 190),
                 fill=(*accent, 88 - band * 7), width=1)
    pen.polygon(((133, 0), (181, 0), (181, 181), (73, 181), (115, 106)),
                fill=(*accent, 20))
    overlay(tile, artwork).save(ASSETS / f"tile-{index}.bmp")
