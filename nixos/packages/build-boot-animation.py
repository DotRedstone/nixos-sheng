"""预生成 Harmony 启动循环、菜单徽章与独立角标。"""

import math
from pathlib import Path
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

font_path, output = sys.argv[1:]
output = Path(output)
output.mkdir(parents=True, exist_ok=True)
size, supersample, frames = 720, 8, 60
record = struct.Struct('<HHHHBBBB')
black = (0, 0, 0)
paper = (247, 251, 255)
white = (235, 244, 255)
deep_blue, light_blue = (82, 119, 195), (126, 186, 228)
# Inter 4.1 的第 30 号字面为 Inter Display SemiBold，与 Harmony 转曲稿一致。
title_font = ImageFont.truetype(font_path, 74 * supersample, index=30)
credit_font = ImageFont.truetype(font_path, 13 * supersample)

# Harmony bloom.svg 的一个花瓣，按 30° 旋转复用。坐标系为 48 × 48。
PETAL = (
    (47.9,24), (47.875,24.39), (47.802,24.777), (47.687,25.161), (47.536,25.539), (47.354,25.912),
    (47.146,26.278), (46.918,26.636), (46.674,26.985), (46.425,27.326), (46.181,27.66),
    (45.947,27.99), (45.728,28.318), (45.528,28.646), (45.353,28.977), (45.207,29.312),
    (45.096,29.653), (45.022,30.004), (44.981,30.367), (44.967,30.74), (44.976,31.124),
    (45.002,31.518), (45.04,31.921), (45.084,32.333), (45.129,32.752), (45.165,33.176),
    (45.184,33.601), (45.181,34.021), (45.153,34.435), (45.094,34.839), (45.002,35.228),
    (44.871,35.6),
)

# NixOS 雪花由 Simon Frankau、Tim Cuthbertson 设计（CC BY 4.0）。
# 按 Harmony 的 Simple Icons 16.41.0 nixos.svg 分成六臂并交替着色。
# https://github.com/NixOS/nixos-artwork/tree/master/logo
ARMS = (
    (
        (14.704,3.183), (11.976,3.187), (10.64,5.499), (13.754,10.925), (7.48,10.909), (4.84,15.589),
        (28.22,15.589), (25.514,10.925), (19.13,10.913), (14.702,3.183),
    ),
    (
        (27.054,3.183), (21.68,3.233), (33.372,23.487), (36.054,18.807), (32.874,13.277),
        (37.354,5.577), (35.988,3.213), (33.316,3.213), (30.176,8.623), (27.056,3.183),
    ),
    (
        (40.828,11.573), (29.136,31.823), (34.528,31.807), (37.73,26.287), (46.636,26.319),
        (48,23.953), (46.668,21.639), (40.408,21.623), (43.556,16.199), (40.826,11.573),
    ),
    (
        (18.864,16.171), (13.472,16.187), (10.27,21.707), (1.364,21.675), (0,24.039), (1.332,26.353),
        (7.592,26.369), (4.442,31.789), (7.172,36.419),
    ),
    (
        (14.66,24.499), (14.648,24.519), (14.644,24.511), (11.96,29.191), (15.14,34.721),
        (10.66,42.421), (12.028,44.785), (14.7,44.785), (14.708,44.773), (14.71,44.773),
        (17.844,39.377), (20.96,44.817), (26.336,44.765), (26.328,44.753), (26.348,44.753),
    ),
    (
        (19.76,32.359), (22.468,37.023), (28.852,37.035), (33.282,44.765), (36.008,44.761),
        (37.344,42.449), (34.23,37.023), (40.504,37.039), (43.144,32.359), (19.762,32.359),
    ),
)


def make_palette(pairs, steps):
    colors = [tuple(round(a + (b - a) * level / steps) for a, b in zip(start, end))
              for start, end in pairs for level in range(steps + 1)]
    palette = Image.new('P', (1, 1))
    palette.putpalette([c for color in colors for c in color])
    return palette


def encode(canvas, extent, palette, clear=True):
    canvas = canvas.resize((extent, extent), Image.Resampling.BOX)
    canvas = canvas.quantize(palette=palette, dither=Image.Dither.NONE).convert('RGB')
    pixels = canvas.load()
    rectangles = [(0, 0, extent, extent, *black, 0)] if clear else []
    left, top, right, bottom = canvas.getbbox()
    active = {}
    for y in range(top, bottom):
        current = {}
        x = left
        while x < right:
            color = pixels[x, y]
            end = x + 1
            while end < right and pixels[end, y] == color:
                end += 1
            if color != black:
                key = (x, end - x, color)
                first, rows = active.pop(key, (y, 0))
                current[key] = (first, rows + 1)
            x = end
        for (x, width, color), (y0, height) in active.items():
            rectangles.append((x, y0, width, height, *color, 0))
        active = current
    for (x, width, color), (y0, height) in active.items():
        rectangles.append((x, y0, width, height, *color, 0))
    if len(rectangles) > 10000:
        raise ValueError(f'Boot frame exceeds painter budget: {len(rectangles)}')
    return b'SFB1' + b''.join(record.pack(*rectangle) for rectangle in rectangles)



def badge(draw, cx, cy, diameter, phase):
    points = []
    for i in range(12):
        angle = math.tau * (i + phase) / 12
        c, s = math.cos(angle) * diameter / 48, math.sin(angle) * diameter / 48
        points.extend((cx + (x - 24) * c - (y - 24) * s,
                       cy + (x - 24) * s + (y - 24) * c) for x, y in PETAL)
    draw.polygon(points, fill=paper)
    for i, arm in enumerate(ARMS):
        scale = .63 * diameter / 48
        draw.polygon([(cx + (x - 24) * scale, cy + (y - 24) * scale) for x, y in arm],
                     fill=light_blue if i % 2 else deep_blue)


palette = make_palette([(black, paper), (black, white), (black, deep_blue), (black, light_blue),
                        (paper, deep_blue), (paper, light_blue)], 3)
logo = Image.new('RGB', (112 * supersample,) * 2, black)
badge(ImageDraw.Draw(logo), logo.width / 2, logo.height / 2, 108 * supersample, 0)
(output / 'menu-logo.sfb').write_bytes(encode(logo, 112, palette))

# 3048 × 2032 上 painter 将 1440 方形居中原样绘制，故设计坐标的原点为 (402,148)。
base = Image.new('RGB', (size * supersample,) * 2, black)
title = ImageDraw.Draw(base)
advances = [title.textlength(ch, font=title_font) for ch in 'NixOS']
spacing = -.032 * title_font.size
cursor = (base.width - sum(advances) - 4 * spacing) / 2
for ch, advance in zip('NixOS', advances):
    title.text((cursor, (518 + .36 * 74) * supersample), ch, font=title_font, fill=white, anchor='ls')
    cursor += advance + spacing

for frame in range(frames):
    canvas = base.copy()
    draw = ImageDraw.Draw(canvas)
    # 两个阶段共享单调时钟，只取稳定循环段。十二瓣每轮转过一瓣，胶囊脉动两次。
    phase = frame / frames
    breath = (1 - math.cos(math.tau * phase)) / 2
    badge(draw, base.width / 2, 277 * supersample, 348 * (1 - .036 * breath) * supersample, phase)
    widths = [16 + 34 * ((1 + math.cos(math.tau * (2 * phase - i / 3))) / 2) ** 2
              for i in range(3)]
    x = (size - sum(widths) - 26) / 2
    for w, color in zip(widths, (light_blue, deep_blue, light_blue)):
        draw.rounded_rectangle((round(x * supersample), 685 * supersample,
                                round((x + w) * supersample) - 1, 701 * supersample - 1),
                               radius=8 * supersample, fill=color)
        x += w + 13
    for suffix, extent in (('', 720), ('-hd', 1440)):
        encoded = encode(canvas, extent, palette)
        for phase_name in ('prepare', 'start'):
            (output / f'{phase_name}{suffix}-{frame:02d}.sfb').write_bytes(encoded)

# A separate layer lets the renderer anchor the credit to the actual screen
# corner, independently of the centered logo and the display aspect ratio.
credit = Image.new('RGB', (size * supersample, size * supersample), black)
ImageDraw.Draw(credit).text((692 * supersample, 692 * supersample),
                           'by dotredstone', font=credit_font,
                           fill=(104, 104, 104), anchor='rs')
for suffix, extent in (('', 720), ('-hd', 1440)):
    (output / f'credit{suffix}-00.sfb').write_bytes(
        encode(credit, extent, make_palette([(black, (104, 104, 104))], 26), clear=False))
print(f'{frames * 4} boot frames + 2 credits + menu logo, '
      f'{sum(p.stat().st_size for p in output.glob("*.sfb"))} bytes')
