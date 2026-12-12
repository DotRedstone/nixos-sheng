#!/usr/bin/env python3
"""Bake anti-aliased Inter fonts and 4x supersampled vector icons into a C header
for sheng-boot-ui.efi and its host off-screen preview renderer.

Zero runtime dependencies: outputs pure const UINT8 / struct tables compatible
with freestanding AArch64 C11 (-mgeneral-regs-only, no FP/NEON).
"""

import sys
from pathlib import Path

from fontTools.ttLib import TTCollection
from PIL import Image, ImageDraw, ImageFont


# [Font Face Lookup]
def find_ttc_index(ttc_path: Path, family: str, style: str) -> int:
    ttc = TTCollection(str(ttc_path))
    for idx, font in enumerate(ttc.fonts):
        name = font["name"]
        fam = name.getDebugName(1) or ""
        sub = name.getDebugName(17) or name.getDebugName(2) or ""
        if fam == family and sub == style:
            return idx
    sys.exit(
        f"Requested Inter face not found in {ttc_path}: "
        f"family={family!r}, style={style!r}"
    )


# [Inter Font Baking]
def bake_fonts(ttc_path: Path):
    specs = [
        ("DISPLAY", "Inter Display Medium", "Medium", 104),
        ("TITLE",   "Inter SemiBold",       "SemiBold", 50),
        ("BODY",    "Inter Medium",         "Medium", 38),
        ("LABEL",   "Inter Medium",         "Medium", 30),
        ("COMPACT_TITLE", "Inter SemiBold", "SemiBold", 26),
        ("CAPTION", "Inter Medium",         "Medium", 21),
        ("MICRO",   "Inter Medium",         "Medium", 16),
    ]

    # ASCII 32..126 (95 glyphs) + index 95 = middle dot U+00B7
    chars = [chr(c) for c in range(32, 127)] + ["\u00b7"]

    banks = []
    glyphs = []
    alpha_bytes = bytearray()

    for bank_name, family, style, px_size in specs:
        ttc_idx = find_ttc_index(ttc_path, family, style)
        font = ImageFont.truetype(str(ttc_path), px_size, index=ttc_idx)
        ascent, descent = font.getmetrics()
        line_height = ascent + descent
        glyph_start = len(glyphs)
        cap_top = max(0, ascent - int(round(px_size * 0.72)))
        cap_height = max(1, ascent - cap_top)

        for ch in chars:
            advance = max(1, int(round(font.getlength(ch))))
            mask, offset = font.getmask2(ch, mode="L")
            gw, gh = mask.size
            x_off, y_off = int(offset[0]), int(offset[1])

            if gw == 0 or gh == 0:
                glyphs.append((0, 0, 0, 0, 0, advance))
                continue

            # Tighten bounding box to strip zero rows/cols and keep binary compact.
            img = Image.frombytes("L", (gw, gh), bytes(mask))
            bbox = img.getbbox()
            if bbox is None:
                glyphs.append((0, 0, 0, 0, 0, advance))
                continue

            bx0, by0, bx1, by1 = bbox
            cropped = img.crop(bbox)
            cw, ch_h = cropped.size
            if ch == "H":
                cap_top = y_off + by0
                cap_height = ch_h
                assert cap_top >= 0, f"negative cap_top={cap_top} for {bank_name}"
            data_off = len(alpha_bytes)
            alpha_bytes.extend(cropped.tobytes())
            glyphs.append((data_off, cw, ch_h, x_off + bx0, y_off + by0, advance))

        assert cap_top >= 0, f"negative cap_top={cap_top} for {bank_name}"
        banks.append((bank_name, px_size, ascent, line_height, cap_top, cap_height, glyph_start))

    return banks, glyphs, alpha_bytes


# 两个系统分别用软件包与平板表示。坐标使用同一 100 单位画板。
def bake_system_icons(size=168, ss=4):
    hi = size * ss
    icons = {}
    for name in ("PACKAGE", "TABLET"):
        canvas = Image.new("L", (hi, hi), 0)
        draw = ImageDraw.Draw(canvas)

        def points(coords):
            return [(round(x * hi / 100), round(y * hi / 100)) for x, y in coords]

        def line(coords, width, color):
            draw_thick_polyline(draw, points(coords), round(width * hi / 100), color)

        if name == "PACKAGE":
            # 三个折面以镂空接缝分开，缩小时仍可辨认。
            draw.polygon(points([(50, 6), (94, 30), (94, 70), (50, 95),
                                 (6, 70), (6, 30)]), fill=255)
            line([(4, 29), (50, 54), (96, 29)], 5, 0)
            line([(50, 54), (50, 97)], 5, 0)
            line([(29, 18), (73, 42), (73, 55)], 5, 0)
        else:
            draw.rounded_rectangle(points([(3, 15), (97, 85)]),
                                   radius=hi // 9, fill=255)
            draw.rounded_rectangle(points([(10, 22), (90, 74)]),
                                   radius=hi // 18, fill=0)
            line([(42, 79), (58, 79)], 2.5, 0)
            draw.rounded_rectangle(points([(16, 28), (36, 68)]),
                                   radius=hi // 30, fill=255)
        icons[name] = canvas.resize((size, size), Image.Resampling.LANCZOS).tobytes()
    return icons


# [4x Supersampled Utility Icons]
def draw_thick_polyline(draw: ImageDraw.ImageDraw, pts, width: int, fill: int = 255):
    draw.line(pts, fill=fill, width=width, joint="curve")
    r = width / 2.0
    for x, y in pts:
        draw.ellipse([x - r, y - r, x + r, y + r], fill=fill)


def bake_dock_icons(size: int = 48, ss: int = 4):
    hi = size * ss
    stroke = max(4, int(round(hi * 0.088)))
    icons = {}

    # 1. Generations (stacked layers icon)
    c = Image.new("L", (hi, hi), 0)
    d = ImageDraw.Draw(c)
    top_diamond = [
        (hi * 0.50, hi * 0.14),
        (hi * 0.86, hi * 0.34),
        (hi * 0.50, hi * 0.54),
        (hi * 0.14, hi * 0.34),
        (hi * 0.50, hi * 0.14),
    ]
    draw_thick_polyline(d, top_diamond, stroke)
    mid_layer = [
        (hi * 0.16, hi * 0.54),
        (hi * 0.50, hi * 0.72),
        (hi * 0.84, hi * 0.54),
    ]
    bot_layer = [
        (hi * 0.16, hi * 0.72),
        (hi * 0.50, hi * 0.90),
        (hi * 0.84, hi * 0.72),
    ]
    draw_thick_polyline(d, mid_layer, stroke)
    draw_thick_polyline(d, bot_layer, stroke)
    icons["GENERATIONS"] = c.resize((size, size), Image.Resampling.LANCZOS).tobytes()

    # 2. U-Boot Menu (rounded terminal >_ icon)
    c = Image.new("L", (hi, hi), 0)
    d = ImageDraw.Draw(c)
    pad = hi * 0.10
    d.rounded_rectangle(
        [pad, hi * 0.16, hi - pad, hi * 0.84],
        radius=hi * 0.16,
        outline=255,
        width=stroke,
    )
    chev = [
        (hi * 0.27, hi * 0.38),
        (hi * 0.44, hi * 0.51),
        (hi * 0.27, hi * 0.64),
    ]
    draw_thick_polyline(d, chev, stroke)
    draw_thick_polyline(d, [(hi * 0.52, hi * 0.64), (hi * 0.73, hi * 0.64)], stroke)
    icons["UBOOT"] = c.resize((size, size), Image.Resampling.LANCZOS).tobytes()

    # 开口圆弧配直角箭头，在小尺寸下仍能读出重启动作。
    c = Image.new("L", (hi, hi), 0)
    d = ImageDraw.Draw(c)
    m = hi * 0.16
    d.arc([m, m, hi - m, hi - m], start=26, end=322, fill=255, width=stroke)
    draw_thick_polyline(d, [(hi * 0.59, hi * 0.36), (hi * 0.82, hi * 0.36),
                            (hi * 0.82, hi * 0.13)], stroke)
    icons["REBOOT"] = c.resize((size, size), Image.Resampling.LANCZOS).tobytes()

    # 4. Back arrow (clean left arrow)
    c = Image.new("L", (hi, hi), 0)
    d = ImageDraw.Draw(c)
    draw_thick_polyline(
        d,
        [(hi * 0.48, hi * 0.22), (hi * 0.20, hi * 0.50), (hi * 0.48, hi * 0.78)],
        stroke,
    )
    draw_thick_polyline(d, [(hi * 0.22, hi * 0.50), (hi * 0.82, hi * 0.50)], stroke)
    icons["BACK"] = c.resize((size, size), Image.Resampling.LANCZOS).tobytes()

    icons["FORWARD"] = Image.frombytes("L", (size, size), icons["BACK"]).transpose(
        Image.Transpose.FLIP_LEFT_RIGHT).tobytes()
    return size, icons


def format_c_bytes(data: bytes, indent: str = "    ", cols: int = 20) -> str:
    lines = []
    for i in range(0, len(data), cols):
        chunk = data[i : i + cols]
        lines.append(indent + ",".join(str(b) for b in chunk) + ",")
    return "\n".join(lines)


def main():
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} INTER_TTC_PATH OUTPUT_HEADER_PATH", file=sys.stderr)
        sys.exit(2)

    ttc_path = Path(sys.argv[1])
    out_path = Path(sys.argv[2])

    banks, glyphs, font_alpha = bake_fonts(ttc_path)
    system_icons = bake_system_icons()
    dock_size, dock_icons = bake_dock_icons(48, ss=4)

    out = []
    out.append("/* Auto-generated by build_ui_assets.py from Inter.ttc + 4x vector icons. */")
    out.append("/* Do not edit manually; regenerated deterministically during Nix build. */")
    out.append("#ifndef SHENG_UI_ASSETS_H")
    out.append("#define SHENG_UI_ASSETS_H")
    out.append("")
    out.append('#include "efi_min.h"')
    out.append("")
    out.append("#define SHENG_FONT_GLYPH_COUNT 96U")
    out.append("#define SHENG_FONT_MIDDOT_IDX  95U")
    out.append("#define SHENG_LOGO_SIZE        168U")
    out.append(f"#define SHENG_DOCK_ICON_SIZE   {dock_size}U")
    out.append("")
    out.append("typedef enum {")
    for idx, (bname, px, _, _, _, _, _) in enumerate(banks):
        out.append(f"    SHENG_FONT_{bname} = {idx}, /* {px}px */")
    out.append(f"    SHENG_FONT_BANK_COUNT = {len(banks)}")
    out.append("} SHENG_FONT_ID;")
    out.append("")
    out.append("typedef struct {")
    out.append("    UINT32 offset;")
    out.append("    UINT16 width;")
    out.append("    UINT16 height;")
    out.append("    INT16  x_off;")
    out.append("    INT16  y_off;")
    out.append("    UINT16 advance;")
    out.append("} SHENG_AA_GLYPH;")
    out.append("")
    out.append("typedef struct {")
    out.append("    UINT16 px_size;")
    out.append("    UINT16 ascent;")
    out.append("    UINT16 line_height;")
    out.append("    UINT16 cap_top;")
    out.append("    UINT16 cap_height;")
    out.append("    UINT16 glyph_start;")
    out.append("} SHENG_FONT_BANK;")
    out.append("")
    out.append("static const SHENG_FONT_BANK SHENG_FONT_BANKS[SHENG_FONT_BANK_COUNT] = {")
    for _, px, ascent, lh, cap_top, cap_h, gstart in banks:
        out.append(f"    {{ {px}U, {ascent}U, {lh}U, {cap_top}U, {cap_h}U, {gstart}U }},")
    out.append("};")
    out.append("")
    out.append(f"static const SHENG_AA_GLYPH SHENG_AA_GLYPHS[{len(glyphs)}] = {{")
    for off, w, h, xo, yo, adv in glyphs:
        out.append(f"    {{ {off}U, {w}U, {h}U, {xo}, {yo}, {adv}U }},")
    out.append("};")
    out.append("")
    out.append(f"static const UINT8 SHENG_FONT_ALPHA[{len(font_alpha)}] = {{")
    out.append(format_c_bytes(bytes(font_alpha)))
    out.append("};")
    out.append("")
    for icon_name, raw in {**system_icons, **dock_icons}.items():
        out.append(f"static const UINT8 SHENG_ICON_{icon_name}[{len(raw)}] = {{")
        out.append(format_c_bytes(raw))
        out.append("};")
        out.append("")
    out.append("#endif /* SHENG_UI_ASSETS_H */")
    out.append("")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(out), encoding="utf-8")
    print(f"Baked {len(banks)} Inter banks and {len(system_icons) + len(dock_icons)} icons")


if __name__ == "__main__":
    main()
