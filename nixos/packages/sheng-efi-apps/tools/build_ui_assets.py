#!/usr/bin/env python3
"""Bake anti-aliased Inter fonts and 4x supersampled vector icons into a C header
for sheng-boot-ui.efi and its host off-screen preview renderer.

Zero runtime dependencies: outputs pure const UINT8 / struct tables compatible
with freestanding AArch64 C11 (-mgeneral-regs-only, no FP/NEON).
"""

import math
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
    # 5 font banks:
    # 0: Display 58px (Inter Display SemiBold)
    # 1: Title   38px (Inter SemiBold)
    # 2: Body    26px (Inter Medium)
    # 3: Caption 21px (Inter Medium)
    # 4: Micro   16px (Inter Medium, compact screens <1800px)
    specs = [
        ("DISPLAY", "Inter Display SemiBold", "SemiBold", 58),
        ("TITLE",   "Inter SemiBold",         "SemiBold", 38),
        ("BODY",    "Inter Medium",           "Medium",   26),
        ("CAPTION", "Inter Medium",           "Medium",   21),
        ("MICRO",   "Inter Medium",           "Medium",   16),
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


# [4x Supersampled NixOS Snowflake (Official Six-Lambda Geometry, CC BY 4.0)]
def bake_nixos_logo(size: int = 168, ss: int = 4):
    # Geometry adapted from NixOS/nixos-artwork/logo/nix-snowflake-colours.svg
    # (matching nixos/packages/build-boot-animation.py).
    arm_steps = (
        (122.19683, 211.67512),
        (-56.15706, 0.5268),
        (-32.6236, -56.8692),
        (-32.85645, 56.5653),
        (-27.90237, -0.011),
        (-14.29086, -24.6896),
        (46.81047, -80.4901),
        (-33.22946, -57.8257),
    )
    arm = [(309.54892 - 407.3, -710.38827 + 715.8)]
    for dx, dy in arm_steps:
        x, y = arm[-1]
        arm.append((x + dx, y + dy))

    # Compute exact bounding radius across all 6 rotated arms to center & scale cleanly.
    all_pts = []
    for idx in range(6):
        ang = math.radians(idx * 60.0)
        c, s = math.cos(ang), math.sin(ang)
        for x, y in arm:
            all_pts.append((x * c - y * s, x * s + y * c))
    min_x = min(p[0] for p in all_pts)
    max_x = max(p[0] for p in all_pts)
    min_y = min(p[1] for p in all_pts)
    max_y = max(p[1] for p in all_pts)
    cx_src = (min_x + max_x) / 2.0
    cy_src = (min_y + max_y) / 2.0
    span = max(max_x - min_x, max_y - min_y)

    hi = size * ss
    scale = (hi * 0.90) / span
    center = hi / 2.0

    light_canvas = Image.new("L", (hi, hi), 0)
    deep_canvas = Image.new("L", (hi, hi), 0)
    draw_light = ImageDraw.Draw(light_canvas)
    draw_deep = ImageDraw.Draw(deep_canvas)

    for idx in range(6):
        ang = math.radians(idx * 60.0)
        c, s = math.cos(ang), math.sin(ang)
        pts = [
            (
                center + ((x * c - y * s) - cx_src) * scale,
                center + ((x * s + y * c) - cy_src) * scale,
            )
            for x, y in arm
        ]
        if idx % 2 == 1:
            draw_light.polygon(pts, fill=255)
        else:
            draw_deep.polygon(pts, fill=255)

    light_img = light_canvas.resize((size, size), Image.Resampling.LANCZOS)
    deep_img = deep_canvas.resize((size, size), Image.Resampling.LANCZOS)
    return light_img.tobytes(), deep_img.tobytes()


# [4x Supersampled Android Robot Head]
def bake_android_logo(size: int = 168, ss: int = 4):
    hi = size * ss
    canvas = Image.new("L", (hi, hi), 0)
    draw = ImageDraw.Draw(canvas)

    cx = hi * 0.50
    base_y = hi * 0.79
    rx = hi * 0.42
    ry = hi * 0.395

    # Tilted dual antennae with rounded endcaps.
    ant_w = max(4, int(round(hi * 0.044)))
    for side in (-1.0, 1.0):
        ang = math.radians(30.0)
        x0 = cx + side * rx * 0.42
        y0 = base_y - ry * 0.80
        length = hi * 0.23
        x1 = x0 + side * math.sin(ang) * length
        y1 = y0 - math.cos(ang) * length
        draw.line([(x0, y0), (x1, y1)], fill=255, width=ant_w)
        cap_r = ant_w / 2.0
        draw.ellipse([x1 - cap_r, y1 - cap_r, x1 + cap_r, y1 + cap_r], fill=255)
        draw.ellipse([x0 - cap_r, y0 - cap_r, x0 + cap_r, y0 + cap_r], fill=255)

    # Classic semicircular dome head.
    dome_box = [cx - rx, base_y - ry, cx + rx, base_y + ry]
    draw.pieslice(dome_box, start=180, end=360, fill=255)

    # Subtle bottom-edge softening (small rounded band so bottom edge isn't razor-harsh).
    bottom_r = hi * 0.025
    draw.rounded_rectangle(
        [cx - rx, base_y - bottom_r, cx + rx, base_y + bottom_r * 0.6],
        radius=bottom_r * 0.8,
        fill=255,
    )

    # Crisp circular eye cutouts.
    eye_r = hi * 0.044
    eye_y = base_y - ry * 0.36
    eye_dx = rx * 0.44
    for side in (-1.0, 1.0):
        ex = cx + side * eye_dx
        draw.ellipse([ex - eye_r, eye_y - eye_r, ex + eye_r, eye_y + eye_r], fill=0)

    img = canvas.resize((size, size), Image.Resampling.LANCZOS)
    return img.tobytes()


# [4x Supersampled Small Dock Icons (34x34)]
def draw_thick_polyline(draw: ImageDraw.ImageDraw, pts, width: int, fill: int = 255):
    draw.line(pts, fill=fill, width=width, joint="curve")
    r = width / 2.0
    for x, y in pts:
        draw.ellipse([x - r, y - r, x + r, y + r], fill=fill)


def bake_dock_icons(size: int = 34, ss: int = 4):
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

    # 3. Reboot (circular refresh arrow icon)
    c = Image.new("L", (hi, hi), 0)
    d = ImageDraw.Draw(c)
    margin = hi * 0.16
    d.arc([margin, margin, hi - margin, hi - margin], start=35, end=315, fill=255, width=stroke)
    # Round start cap at 35 deg
    rad = (hi / 2.0 - margin) - stroke / 2.0
    ang_s = math.radians(35.0)
    sx = hi / 2.0 + math.cos(ang_s) * rad
    sy = hi / 2.0 + math.sin(ang_s) * rad
    cr = stroke / 2.0
    d.ellipse([sx - cr, sy - cr, sx + cr, sy + cr], fill=255)
    # Crisp arrowhead at 315 deg (top-right pointing clockwise/down-right)
    ang_e = math.radians(315.0)
    ex = hi / 2.0 + math.cos(ang_e) * rad
    ey = hi / 2.0 + math.sin(ang_e) * rad
    # Tangent vector (clockwise in screen coords: (-sin, cos))
    tx, ty = -math.sin(ang_e), math.cos(ang_e)
    nx, ny = math.cos(ang_e), math.sin(ang_e)
    ah = hi * 0.16
    tip = (ex + tx * ah * 0.65, ey + ty * ah * 0.65)
    wing1 = (ex - tx * ah * 0.55 + nx * ah * 0.65, ey - ty * ah * 0.55 + ny * ah * 0.65)
    wing2 = (ex - tx * ah * 0.55 - nx * ah * 0.65, ey - ty * ah * 0.55 - ny * ah * 0.65)
    d.polygon([tip, wing1, wing2], fill=255)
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
    nix_light, nix_deep = bake_nixos_logo(168, ss=4)
    android_mask = bake_android_logo(168, ss=4)
    dock_size, dock_icons = bake_dock_icons(34, ss=4)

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
    out.append(f"static const UINT8 SHENG_ICON_NIXOS_LIGHT[{len(nix_light)}] = {{")
    out.append(format_c_bytes(nix_light))
    out.append("};")
    out.append("")
    out.append(f"static const UINT8 SHENG_ICON_NIXOS_DEEP[{len(nix_deep)}] = {{")
    out.append(format_c_bytes(nix_deep))
    out.append("};")
    out.append("")
    out.append(f"static const UINT8 SHENG_ICON_ANDROID[{len(android_mask)}] = {{")
    out.append(format_c_bytes(android_mask))
    out.append("};")
    out.append("")
    for icon_name in ("GENERATIONS", "UBOOT", "REBOOT", "BACK"):
        raw = dock_icons[icon_name]
        out.append(f"static const UINT8 SHENG_ICON_{icon_name}[{len(raw)}] = {{")
        out.append(format_c_bytes(raw))
        out.append("};")
        out.append("")
    out.append("#endif /* SHENG_UI_ASSETS_H */")
    out.append("")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(out), encoding="utf-8")
    total_raw = (
        len(font_alpha)
        + len(nix_light)
        + len(nix_deep)
        + len(android_mask)
        + sum(len(v) for v in dock_icons.values())
    )
    print(
        f"Baked {out_path.name}: {len(banks)} Inter banks ({len(font_alpha)} B alpha), "
        f"NixOS 168x168x2 + Android 168x168 + 4x dock {dock_size}x{dock_size} "
        f"(total raw assets = {total_raw} bytes)"
    )


if __name__ == "__main__":
    main()
