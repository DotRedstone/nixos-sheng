#!/usr/bin/env python3
"""将 Harmony 路径和 Inter Display 烘焙为可按行解码的 8 位覆盖率。"""

import json
import math
import re
import sys
from pathlib import Path
from xml.etree import ElementTree

from fontTools.pens.basePen import BasePen
from fontTools.svgLib.path import parse_path
from fontTools.ttLib import TTCollection
from PIL import Image, ImageDraw, ImageFont

ASSETS = Path(__file__).resolve().parents[1] / "assets"


class Outline(BasePen):
    """保留 SVG nonzero 绕组，避免反向子路径的镂空被填实。"""

    def __init__(self, size):
        super().__init__(None)
        self.scale = size / 48
        self.rows = [[] for _ in range(size)]

    def _moveTo(self, point):
        self.first = self.last = point

    def _closePath(self):
        self._lineTo(self.first)

    _endPath = _closePath

    def _lineTo(self, point):
        x, y = (v * self.scale for v in self.last)
        u, v = (a * self.scale for a in point)
        self.last = point
        lo = max(0, math.ceil(min(y, v) - .5))
        hi = min(len(self.rows), math.ceil(max(y, v) - .5))
        for row in range(lo, hi):
            cross = x + (row + .5 - y) * (u - x) / (v - y)
            self.rows[row].append((math.ceil(cross - .5), 1 if v > y else -1))

    def _curveToOne(self, a, b, c):
        start = self.last
        # 曲线细分的弦误差控制在一个超采样子像素以内。
        bend = max(abs(p - 2*q + r) for p, q, r, t in zip(start, a, b, c)
                   for p, q, r in ((p, q, r), (q, r, t)))
        steps = max(1, math.ceil(math.sqrt(4 * bend * self.scale)))
        for i in range(1, steps + 1):
            t = i / steps
            s = 1 - t
            self._lineTo(tuple(s**3*p + 3*t*s*s*q + 3*s*t*t*r + t**3*u
                               for p, q, r, u in zip(start, a, b, c)))


def raster(path, size):
    high = size * 4
    pen = Outline(high)
    parse_path(path, pen)
    im = Image.new("L", (high, high))
    draw = ImageDraw.Draw(im)
    for y, row in enumerate(pen.rows):
        winding = 0
        for x, sign in sorted(row):
            if not winding:
                start = x
            winding += sign
            if not winding and x > start:
                draw.line((start, y, x-1, y), fill=255)
        assert not winding
    return im.resize((size, size), Image.Resampling.BOX)


def wave():
    im = Image.new("L", (176*8, 18*8))
    draw = ImageDraw.Draw(im)
    for i in range(168*8+1):
        t = i % 112 / 112
        x = 32+i
        y = round(72 + (1 if i//112 % 2 else -1)*160*t*(1-t))
        draw.ellipse((x-28, y-28, x+27, y+27), fill=255)
    return im.resize((352, 36), Image.Resampling.BOX)


def main(ttc, output, theme="dusk"):
    design = json.loads((ASSETS / "design.json").read_text())
    palette = design["themes"][theme]
    data = bytearray()
    rows = []
    masks = []

    def mask(image):
        # 每行独立压缩，0 和 255 后跟游程长度；边缘像素保留完整精度。
        start = len(rows)
        for y in range(image.height):
            rows.append(len(data))
            line = image.crop((0, y, image.width, y+1)).tobytes()
            for token in re.findall(rb"\x00{1,255}|\xff{1,255}|.", line, re.S):
                data.append(token[0])
                if token[0] in (0, 255):
                    data.append(len(token))
        masks.append((start, *image.size))
        return len(masks)-1

    icons = {}
    for svg in sorted((ASSETS / "Icons").glob("*.svg")):
        root = ElementTree.parse(svg).getroot()
        assert root.get("viewBox") == "0 0 48 48" and len(root) == 1
        path = root[0].attrib["d"]
        name = svg.stem
        size = {"bloom": 720, "android": 600, "macos": 432, "nixos": 448}.get(name, 304)
        if name in ("arrow_back", "chevron_left", "chevron_right", "play_arrow", "close", "check", "layers"):
            size = 112
        icons[name] = mask(raster(path, size))
        if name == "nixos":
            arms = re.findall("M[^M]+", path)
            assert len(arms) == 6
            for index, color in enumerate(("blue", "ice")):
                icons[color] = mask(raster("".join(arms[index::2]), size))
    icons["wave"] = mask(wave())

    faces = TTCollection(ttc, lazy=True)
    idx, face = next((i, f) for i, f in enumerate(faces.fonts)
                     if f["name"].getDebugName(4) == "Inter Display SemiBold")
    units = face["head"].unitsPerEm
    glyphs = []
    for size in (32, 68, 172, 208):
        font = ImageFont.truetype(ttc, size, index=idx)
        for code in range(32, 127):
            ch = chr(code)
            if size == 208 and not ch.isdigit():
                glyphs.append((0, 0, 0, 0))
                continue
            advance = face["hmtx"][face.getBestCmap()[code]][0]
            raw, (x, y) = font.getmask2(ch, mode="L", anchor="ls")
            img = Image.frombytes("L", raw.size, bytes(raw))
            bounds = img.getbbox()
            if bounds:
                x += bounds[0]
                y += bounds[1]
                glyphs.append((mask(img.crop(bounds)), x, y, advance))
            else:
                glyphs.append((0, 0, 0, advance))

    def array(ctype, name, values, cols=24):
        out.append(f"static const {ctype} {name}[] = {{")
        for i in range(0, len(values), cols):
            out.append(",".join(map(str, values[i:i+cols])) + ",")
        out.append("};")

    out = ['/* Harmony 图标与 Inter Display，来源与许可见 assets/Credits。 */']
    out.extend(f"#define ICON_{key.upper()} {value}" for key, value in icons.items())
    out.extend(f"#define COLOR_{key.upper()} 0x{value[1:]}" for key, value in palette.items())
    out += [f"#define MIST {int(theme == 'mist')}", f"#define STEEL {int(theme == 'steel')}",
            f"#define FONT_UNITS {units}", f"#define MAX_ROW {max(m[1] for m in masks)}"]
    array("UINT8", "coverage", data)
    array("UINT32", "row_start", rows, 12)
    for typ, name, values in (("Mask", "masks", masks), ("Glyph", "glyphs", glyphs)):
        array(typ, name, ["{" + ",".join(map(str, item)) + "}" for item in values], 4)
    out.append("static const Brand brands[] = {")
    for b in design["systems"]:
        colors = ", ".join("0x" + b[key][1:] for key in ("base", "ink", "markDark", "markLight"))
        out.append(f'    {{"{b["id"]}", "{b["name"]}", ICON_{b["id"].upper()}, {b["size"]}, {colors}}},')
    out.append("};")
    Path(output).write_text("\n".join(out) + "\n")
    print(f"{len(icons)} icons, {len(rows)} rows, {len(data)} alpha bytes")


if __name__ == "__main__":
    main(*sys.argv[1:])
