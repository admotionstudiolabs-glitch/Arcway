#!/usr/bin/env python3
"""Render the Arcway wallpaper and six original tile illustrations."""

from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ASSETS = Path(__file__).resolve().parents[1] / "assets"
WIDTH, HEIGHT = 1280, 720
rng = np.random.default_rng(42)
y, x = np.mgrid[:HEIGHT, :WIDTH]


def glow(cx, cy, sx, sy):
    return np.exp(-0.5 * (((x - cx) / sx) ** 2 + ((y - cy) / sy) ** 2))


sky = np.zeros((HEIGHT, WIDTH, 3)) + (5, 10, 24)
sky += glow(978, 239, 215, 160)[..., None] * (15, 34, 85)
sky += glow(675, 382, 460, 53)[..., None] * (6, 25, 61)
sky += glow(1172, 427, 232, 73)[..., None] * (12, 28, 51)
distance = np.sqrt((x - 956.0) ** 2 + (y - 251.0) ** 2)
edge = distance - 151
angle = np.arctan2(y - 251, x - 956)
radiance = 0.36 + 0.64 * (0.5 + 0.5 * np.cos(angle + 0.96)) ** 2
sky += (np.exp(-np.abs(edge) / 18) * radiance)[..., None] * (12, 44, 105)
inside = np.clip((distance - 149) / 3, 0, 1)
shade = glow(1034, 154, 85, 100)
planet = np.zeros_like(sky) + (6, 12, 28) + shade[..., None] * (13, 26, 54)
sky = sky * inside[..., None] + planet * (1 - inside[..., None])
sky += (np.exp(-0.5 * (edge / 1.35) ** 2) * radiance)[..., None] * (106, 153, 205)
sky += rng.normal(0, 0.65, (HEIGHT, WIDTH, 1))
image = Image.fromarray(np.uint8(np.clip(sky, 0, 255)))
draw = ImageDraw.Draw(image)
for _ in range(420):
    sx, sy = int(rng.integers(465, 1280)), int(rng.integers(70, 418))
    if distance[sy, sx] < 155:
        continue
    value = int(rng.integers(19, 70))
    draw.point((sx, sy), fill=(value // 2, value, min(value + 29, 255)))
for sx, sy in ((688, 149), (1153, 145), (1090, 292), (777, 241), (1201, 323)):
    draw.line((sx - 3, sy, sx + 3, sy), fill=(41, 80, 128))
    draw.line((sx, sy - 3, sx, sy + 3), fill=(53, 100, 153))
    draw.point((sx, sy), fill=(126, 181, 225))

arcs = Image.new("RGBA", image.size)
pen = ImageDraw.Draw(arcs)
for index in range(37):
    points = []
    for sx in range(-20, 1310, 8):
        t = sx / 1280
        ridge = 469 + 61 * np.sin(2.8 * t + 0.46) - 200 * t
        sy = ridge + index * (1.15 + t * 2.7) + 25 * np.sin(t * 7 + index * 0.053)
        points.append((sx, sy))
    strength = 3 + int(26 * np.sin(np.pi * (index + 1) / 38) ** 2)
    pen.line(points, fill=(71, 145, 232, strength), width=1)
image = Image.alpha_composite(image.convert("RGBA"), arcs)
image = image.convert("RGB")
image.save(ASSETS / "sky.bmp")

palettes = [
    ((9, 24, 57), (26, 69, 129), (77, 139, 234)),
    ((10, 34, 48), (23, 81, 98), (59, 148, 156)),
    ((12, 26, 55), (28, 53, 112), (67, 111, 199)),
    ((24, 25, 53), (66, 50, 110), (121, 99, 196)),
    ((15, 30, 45), (39, 67, 87), (93, 133, 159)),
    ((31, 22, 44), (70, 46, 76), (143, 83, 133)),
]
ty, tx = np.mgrid[:140, :176]
for index, (low, high, line) in enumerate(palettes):
    light = np.exp(-((tx - 131) / 125) ** 2 - ((ty - 15) / 99) ** 2) * 0.78
    pixels = np.array(low) + light[..., None] * (np.array(high) - low)
    pixels += rng.normal(0, 0.46, (140, 176, 1))
    tile = Image.fromarray(np.uint8(np.clip(pixels, 0, 255)))
    geometry = Image.new("RGBA", tile.size)
    pen = ImageDraw.Draw(geometry)
    for ring in range(7):
        radius = 24 + ring * 11
        pen.ellipse((148 - radius, 21 - radius, 148 + radius, 21 + radius),
                    outline=(*line, 84 - ring * 8))
    for stripe in range(4):
        pen.line((107 + stripe * 18, 98, 179 + stripe * 18, 26),
                 fill=(*line, 38))
    tile = Image.alpha_composite(tile.convert("RGBA"), geometry)
    tile.convert("RGB").save(ASSETS / f"tile-{index}.bmp")
