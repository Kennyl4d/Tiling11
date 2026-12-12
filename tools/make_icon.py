#!/usr/bin/env python3
"""Draws assets/tiling11.ico and assets/tiling11.png (Windows 11 style tiles)."""
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent

def draw(size):
    s = size * 4
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    # Vertical gradient background in a rounded square.
    grad = Image.new("RGBA", (s, s))
    top, bottom = (0x4C, 0xC2, 0xFF), (0x00, 0x5F, 0xB8)
    gd = ImageDraw.Draw(grad)
    for y in range(s):
        t = y / (s - 1)
        gd.line([(0, y), (s, y)], fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,))
    mask = Image.new("L", (s, s), 0)
    pad = round(s * 0.04)
    ImageDraw.Draw(mask).rounded_rectangle([pad, pad, s - pad, s - pad], radius=round(s * 0.22), fill=255)
    img.paste(grad, (0, 0), mask)
    d = ImageDraw.Draw(img)
    m = round(s * 0.2)          # inner margin
    g = max(round(s * 0.06), 4)  # gap between tiles
    r = round(s * 0.06)
    inner = s - 2 * m
    mid_x = m + round(inner * 0.55)
    mid_y = m + inner // 2
    white = (255, 255, 255, 255)
    soft = (255, 255, 255, 215)
    d.rounded_rectangle([m, m, mid_x - g // 2, s - m], radius=r, fill=white)
    d.rounded_rectangle([mid_x + g // 2, m, s - m, mid_y - g // 2], radius=r, fill=soft)
    d.rounded_rectangle([mid_x + g // 2, mid_y + g // 2, s - m, s - m], radius=r, fill=soft)
    return img.resize((size, size), Image.LANCZOS)

sizes = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]
images = [draw(n) for n in sizes]
images[-1].save(ROOT / "assets" / "tiling11.ico", sizes=[(n, n) for n in sizes], append_images=images[:-1])
draw(512).save(ROOT / "assets" / "tiling11.png")
print("icon written")
