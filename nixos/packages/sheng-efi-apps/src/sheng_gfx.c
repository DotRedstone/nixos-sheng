/*
 * Pure-integer 8-bit anti-aliased Obsidian Glass graphics renderer.
 * Supports smooth vertical micro-gradients, top specular glass highlights,
 * radial glow halos, 4x4 antialiased rounded corners, baked 4x vector icons,
 * and baked Inter proportional anti-aliased fonts with zero FP/NEON usage.
 */
#include "sheng_gfx.h"

/* [Pure-Integer 8-bit & 4-bit Alpha Blending] */
static inline SHENG_COLOR blend255(SHENG_COLOR bg, SHENG_COLOR fg, UINT32 alpha)
{
    SHENG_COLOR out;
    UINT32 inv;

    if (alpha == 0) {
        return bg;
    }
    if (alpha >= 255U) {
        return fg;
    }
    inv = 255U - alpha;
    out.Blue  = (UINT8)(((UINT32)fg.Blue  * alpha + (UINT32)bg.Blue  * inv + 127U) / 255U);
    out.Green = (UINT8)(((UINT32)fg.Green * alpha + (UINT32)bg.Green * inv + 127U) / 255U);
    out.Red   = (UINT8)(((UINT32)fg.Red   * alpha + (UINT32)bg.Red   * inv + 127U) / 255U);
    out.Reserved = 0;
    return out;
}

static inline SHENG_COLOR blend16(SHENG_COLOR bg, SHENG_COLOR fg, UINT32 alpha)
{
    SHENG_COLOR out;
    UINT32 inv;

    if (alpha == 0) {
        return bg;
    }
    if (alpha >= 16U) {
        return fg;
    }
    inv = 16U - alpha;
    out.Blue  = (UINT8)(((UINT32)fg.Blue  * alpha + (UINT32)bg.Blue  * inv + 8U) >> 4);
    out.Green = (UINT8)(((UINT32)fg.Green * alpha + (UINT32)bg.Green * inv + 8U) >> 4);
    out.Red   = (UINT8)(((UINT32)fg.Red   * alpha + (UINT32)bg.Red   * inv + 8U) >> 4);
    out.Reserved = 0;
    return out;
}

static inline SHENG_COLOR lerp_row_color(SHENG_COLOR top, SHENG_COLOR bot, INT32 row, INT32 total_h)
{
    UINT32 t;
    if (total_h <= 1 || row <= 0) {
        return top;
    }
    if (row >= total_h - 1) {
        return bot;
    }
    t = (UINT32)(((UINT64)(UINT32)row * 255ULL) / (UINT64)(UINT32)(total_h - 1));
    return blend255(top, bot, t);
}

/* [Screen & Region Management] */
VOID sheng_gfx_fill_screen(SHENG_GFX *gfx, SHENG_COLOR color)
{
    if (!gfx || !gfx->fill_fn || gfx->screen_w == 0 || gfx->screen_h == 0) {
        return;
    }
    gfx->fill_fn(gfx->backend_ctx, color, 0, 0, gfx->screen_w, gfx->screen_h);
}

BOOLEAN sheng_gfx_begin_region(SHENG_GFX *gfx, UINT32 w, UINT32 h, SHENG_COLOR bg)
{
    UINT32 total;
    UINT32 i;

    if (!gfx || !gfx->surface.pixels || w == 0 || h == 0) {
        return FALSE;
    }
    if ((UINT64)w * (UINT64)h > (UINT64)gfx->surface.capacity_pixels) {
        return FALSE;
    }
    gfx->surface.width = w;
    gfx->surface.height = h;
    total = w * h;
    for (i = 0; i < total; i++) {
        gfx->surface.pixels[i] = bg;
    }
    return TRUE;
}

VOID sheng_gfx_commit_region(SHENG_GFX *gfx, UINT32 dst_x, UINT32 dst_y)
{
    UINT32 w;
    UINT32 h;

    if (!gfx || !gfx->commit_fn || !gfx->surface.pixels) {
        return;
    }
    if (dst_x >= gfx->screen_w || dst_y >= gfx->screen_h) {
        return;
    }
    w = gfx->surface.width;
    h = gfx->surface.height;
    if (w > gfx->screen_w - dst_x) {
        w = gfx->screen_w - dst_x;
    }
    if (h > gfx->screen_h - dst_y) {
        h = gfx->screen_h - dst_y;
    }
    if (w == 0 || h == 0) {
        return;
    }
    gfx->commit_fn(
        gfx->backend_ctx,
        gfx->surface.pixels,
        dst_x,
        dst_y,
        w,
        h,
        gfx->surface.width);
}

/* [Solid Clipped Rectangle] */
VOID sheng_surf_fill_rect(SHENG_SURFACE *s, INT32 x, INT32 y, INT32 w, INT32 h, SHENG_COLOR color)
{
    INT32 x0;
    INT32 y0;
    INT32 x1;
    INT32 y1;
    INT32 row;
    INT32 col;

    if (!s || !s->pixels || w <= 0 || h <= 0) {
        return;
    }
    x0 = (x < 0) ? 0 : x;
    y0 = (y < 0) ? 0 : y;
    x1 = x + w;
    y1 = y + h;
    if (x1 > (INT32)s->width) {
        x1 = (INT32)s->width;
    }
    if (y1 > (INT32)s->height) {
        y1 = (INT32)s->height;
    }
    if (x0 >= x1 || y0 >= y1) {
        return;
    }

    for (row = y0; row < y1; row++) {
        SHENG_COLOR *dst = s->pixels + (UINT32)row * s->width + (UINT32)x0;
        for (col = x0; col < x1; col++) {
            *dst++ = color;
        }
    }
}

static VOID fill_rect_grad_band(
    SHENG_SURFACE *s,
    INT32 x,
    INT32 y,
    INT32 w,
    INT32 h,
    INT32 grad_y0,
    INT32 grad_h,
    SHENG_COLOR fill_top,
    SHENG_COLOR fill_bot)
{
    INT32 x0;
    INT32 y0;
    INT32 x1;
    INT32 y1;
    INT32 row;
    INT32 col;

    if (!s || !s->pixels || w <= 0 || h <= 0) {
        return;
    }
    x0 = (x < 0) ? 0 : x;
    y0 = (y < 0) ? 0 : y;
    x1 = x + w;
    y1 = y + h;
    if (x1 > (INT32)s->width) {
        x1 = (INT32)s->width;
    }
    if (y1 > (INT32)s->height) {
        y1 = (INT32)s->height;
    }
    if (x0 >= x1 || y0 >= y1) {
        return;
    }

    for (row = y0; row < y1; row++) {
        SHENG_COLOR c = lerp_row_color(fill_top, fill_bot, row - grad_y0, grad_h);
        SHENG_COLOR *dst = s->pixels + (UINT32)row * s->width + (UINT32)x0;
        for (col = x0; col < x1; col++) {
            *dst++ = c;
        }
    }
}

/* [4x4 Subpixel-Antialiased Rounded Corners with Vertical Gradient] */
static VOID draw_corner_aa_grad(
    SHENG_SURFACE *s,
    INT32 px_base,
    INT32 py_base,
    INT32 radius,
    INT32 border_w,
    BOOLEAN flip_x,
    BOOLEAN flip_y,
    INT32 grad_y0,
    INT32 grad_h,
    SHENG_COLOR fill_top,
    SHENG_COLOR fill_bot,
    SHENG_COLOR border)
{
    INT32 r_outer_8 = radius * 8;
    INT32 r_inner_8 = (radius > border_w) ? ((radius - border_w) * 8) : 0;
    INT64 r_outer_sq = (INT64)r_outer_8 * (INT64)r_outer_8;
    INT64 r_inner_sq = (INT64)r_inner_8 * (INT64)r_inner_8;
    INT32 dy;
    INT32 dx;

    for (dy = 0; dy < radius; dy++) {
        INT32 py = flip_y ? (py_base + (radius - 1 - dy)) : (py_base + dy);
        SHENG_COLOR row_fill;
        if (py < 0 || py >= (INT32)s->height) {
            continue;
        }
        row_fill = lerp_row_color(fill_top, fill_bot, py - grad_y0, grad_h);
        for (dx = 0; dx < radius; dx++) {
            INT32 px = flip_x ? (px_base + (radius - 1 - dx)) : (px_base + dx);
            UINT32 outer_cov = 0;
            UINT32 inner_cov = 0;
            INT32 sy;
            INT32 sx;
            SHENG_COLOR bg;
            SHENG_COLOR out_col;

            if (px < 0 || px >= (INT32)s->width) {
                continue;
            }

            for (sy = 0; sy < 4; sy++) {
                INT64 cy = (INT64)r_outer_8 - (INT64)(dy * 8 + sy * 2 + 1);
                INT64 cy2 = cy * cy;
                for (sx = 0; sx < 4; sx++) {
                    INT64 cx = (INT64)r_outer_8 - (INT64)(dx * 8 + sx * 2 + 1);
                    INT64 d2 = cx * cx + cy2;
                    if (d2 <= r_outer_sq) {
                        outer_cov++;
                        if (r_inner_8 > 0 && d2 <= r_inner_sq) {
                            inner_cov++;
                        }
                    }
                }
            }

            if (outer_cov == 0) {
                continue;
            }

            bg = s->pixels[(UINT32)py * s->width + (UINT32)px];
            if (border_w > 0) {
                out_col = blend16(bg, border, outer_cov);
                if (inner_cov > 0) {
                    out_col = blend16(out_col, row_fill, inner_cov);
                }
            } else {
                out_col = blend16(bg, row_fill, outer_cov);
            }
            s->pixels[(UINT32)py * s->width + (UINT32)px] = out_col;
        }
    }
}

VOID sheng_surf_round_rect_grad(
    SHENG_SURFACE *s,
    INT32 x,
    INT32 y,
    INT32 w,
    INT32 h,
    INT32 radius,
    INT32 border_w,
    SHENG_COLOR fill_top,
    SHENG_COLOR fill_bot,
    SHENG_COLOR border,
    SHENG_COLOR top_sheen,
    UINT8 sheen_alpha)
{
    INT32 max_r;
    INT32 r;
    INT32 bw;

    if (!s || !s->pixels || w <= 0 || h <= 0) {
        return;
    }

    max_r = (w < h ? w : h) / 2;
    r = (radius > max_r) ? max_r : radius;
    if (r < 0) {
        r = 0;
    }
    bw = (border_w < 0) ? 0 : border_w;
    if (bw > max_r) {
        bw = max_r;
    }

    if (r == 0) {
        if (bw > 0) {
            sheng_surf_fill_rect(s, x, y, w, h, border);
            fill_rect_grad_band(s, x + bw, y + bw, w - 2 * bw, h - 2 * bw, y, h, fill_top, fill_bot);
        } else {
            fill_rect_grad_band(s, x, y, w, h, y, h, fill_top, fill_bot);
        }
        return;
    }

    /* Fast gradient bands for flat interior. */
    fill_rect_grad_band(s, x + r, y + bw, w - 2 * r, h - 2 * bw, y, h, fill_top, fill_bot);
    fill_rect_grad_band(s, x + bw, y + r, r - bw, h - 2 * r, y, h, fill_top, fill_bot);
    fill_rect_grad_band(s, x + w - r, y + r, r - bw, h - 2 * r, y, h, fill_top, fill_bot);

    if (bw > 0) {
        sheng_surf_fill_rect(s, x + r, y, w - 2 * r, bw, border);
        sheng_surf_fill_rect(s, x + r, y + h - bw, w - 2 * r, bw, border);
        sheng_surf_fill_rect(s, x, y + r, bw, h - 2 * r, border);
        sheng_surf_fill_rect(s, x + w - bw, y + r, bw, h - 2 * r, border);
    }

    /* Four smooth 4x4 antialiased corners. */
    draw_corner_aa_grad(s, x,         y,         r, bw, FALSE, FALSE, y, h, fill_top, fill_bot, border);
    draw_corner_aa_grad(s, x + w - r, y,         r, bw, TRUE,  FALSE, y, h, fill_top, fill_bot, border);
    draw_corner_aa_grad(s, x,         y + h - r, r, bw, FALSE, TRUE,  y, h, fill_top, fill_bot, border);
    draw_corner_aa_grad(s, x + w - r, y + h - r, r, bw, TRUE,  TRUE,  y, h, fill_top, fill_bot, border);

    /* Subtle Obsidian Glass top inner highlight rim fading across 2px under top border. */
    if (sheen_alpha > 0 && w > 2 * r + 8) {
        INT32 sx0 = x + r;
        INT32 sx1 = x + w - r;
        INT32 span = sx1 - sx0;
        INT32 half = (span > 1) ? (span / 2) : 1;
        INT32 row_off;

        for (row_off = 0; row_off < 2; row_off++) {
            INT32 py = y + bw + row_off;
            UINT32 row_a = (row_off == 0) ? (UINT32)sheen_alpha : ((UINT32)sheen_alpha / 3U);
            INT32 px;
            if (py < 0 || py >= (INT32)s->height || row_a == 0) {
                continue;
            }
            for (px = sx0; px < sx1; px++) {
                INT32 dist = px - (sx0 + half);
                UINT32 edge_falloff;
                UINT32 eff_a;
                if (px < 0 || px >= (INT32)s->width) {
                    continue;
                }
                if (dist < 0) {
                    dist = -dist;
                }
                edge_falloff = (UINT32)(half - dist);
                eff_a = (row_a * (edge_falloff + (UINT32)half)) / (UINT32)(2 * half);
                s->pixels[(UINT32)py * s->width + (UINT32)px] =
                    blend255(s->pixels[(UINT32)py * s->width + (UINT32)px], top_sheen, eff_a);
            }
        }
    }
}

VOID sheng_surf_round_rect(
    SHENG_SURFACE *s,
    INT32 x,
    INT32 y,
    INT32 w,
    INT32 h,
    INT32 radius,
    INT32 border_w,
    SHENG_COLOR fill,
    SHENG_COLOR border)
{
    sheng_surf_round_rect_grad(s, x, y, w, h, radius, border_w, fill, fill, border, fill, 0U);
}

/* [4x4 Subpixel-Antialiased Solid Circle] */
VOID sheng_surf_circle(SHENG_SURFACE *s, INT32 cx, INT32 cy, INT32 radius, SHENG_COLOR color)
{
    INT32 r8 = radius * 8;
    INT64 r2 = (INT64)r8 * (INT64)r8;
    INT32 dy;
    INT32 dx;

    if (!s || !s->pixels || radius <= 0) {
        return;
    }
    for (dy = -radius; dy <= radius; dy++) {
        INT32 py = cy + dy;
        if (py < 0 || py >= (INT32)s->height) {
            continue;
        }
        for (dx = -radius; dx <= radius; dx++) {
            INT32 px = cx + dx;
            UINT32 cov = 0;
            INT32 sy;
            INT32 sx;
            if (px < 0 || px >= (INT32)s->width) {
                continue;
            }
            for (sy = 0; sy < 4; sy++) {
                INT64 qy = (INT64)(dy * 8 + sy * 2 + 1 - 4);
                INT64 qy2 = qy * qy;
                for (sx = 0; sx < 4; sx++) {
                    INT64 qx = (INT64)(dx * 8 + sx * 2 + 1 - 4);
                    if (qx * qx + qy2 <= r2) {
                        cov++;
                    }
                }
            }
            if (cov > 0) {
                s->pixels[(UINT32)py * s->width + (UINT32)px] =
                    blend16(s->pixels[(UINT32)py * s->width + (UINT32)px], color, cov);
            }
        }
    }
}

/* [Pure-Integer Smooth Radial Ambient Halo (Quadratic-Squared Falloff)] */
VOID sheng_surf_radial_glow(
    SHENG_SURFACE *s,
    INT32 cx,
    INT32 cy,
    INT32 radius,
    SHENG_COLOR glow_color,
    UINT8 max_alpha)
{
    INT32 x0;
    INT32 y0;
    INT32 x1;
    INT32 y1;
    INT32 py;
    INT32 px;
    INT64 r2;

    if (!s || !s->pixels || radius <= 0 || max_alpha == 0) {
        return;
    }

    r2 = (INT64)radius * (INT64)radius;
    x0 = cx - radius;
    y0 = cy - radius;
    x1 = cx + radius;
    y1 = cy + radius;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (INT32)s->width)  x1 = (INT32)s->width;
    if (y1 > (INT32)s->height) y1 = (INT32)s->height;

    for (py = y0; py < y1; py++) {
        INT64 dy = (INT64)(py - cy);
        INT64 dy2 = dy * dy;
        SHENG_COLOR *row_ptr = s->pixels + (UINT32)py * s->width;
        for (px = x0; px < x1; px++) {
            INT64 dx = (INT64)(px - cx);
            INT64 d2 = dx * dx + dy2;
            if (d2 >= r2) {
                continue;
            }
            /* t in [0..255]: (1 - d^2/r^2)^2 gives silky soft Gaussian-like halo. */
            UINT32 t = (UINT32)(((UINT64)(r2 - d2) * 255ULL) / (UINT64)r2);
            UINT32 t2 = (t * t + 127U) / 255U;
            UINT32 alpha = (t2 * (UINT32)max_alpha + 127U) / 255U;
            if (alpha > 0) {
                row_ptr[px] = blend255(row_ptr[px], glow_color, alpha);
            }
        }
    }
}

/* [8-bit Anti-Aliased Mask Blitting (1:1 & Pure-Integer Bilinear Scale)] */
VOID sheng_surf_alpha_mask(
    SHENG_SURFACE *s,
    INT32 x,
    INT32 y,
    const UINT8 *mask,
    UINT32 w,
    UINT32 h,
    SHENG_COLOR color,
    UINT8 opacity)
{
    UINT32 row;
    UINT32 col;

    if (!s || !s->pixels || !mask || w == 0 || h == 0 || opacity == 0) {
        return;
    }

    for (row = 0; row < h; row++) {
        INT32 py = y + (INT32)row;
        const UINT8 *src_row;
        SHENG_COLOR *dst_row;
        if (py < 0 || py >= (INT32)s->height) {
            continue;
        }
        src_row = mask + row * w;
        dst_row = s->pixels + (UINT32)py * s->width;
        for (col = 0; col < w; col++) {
            INT32 px = x + (INT32)col;
            UINT32 a = src_row[col];
            if (a == 0 || px < 0 || px >= (INT32)s->width) {
                continue;
            }
            if (opacity < 255U) {
                a = (a * (UINT32)opacity + 127U) / 255U;
                if (a == 0) {
                    continue;
                }
            }
            dst_row[px] = blend255(dst_row[px], color, a);
        }
    }
}

VOID sheng_surf_alpha_mask_scaled(
    SHENG_SURFACE *s,
    INT32 x,
    INT32 y,
    UINT32 dst_w,
    UINT32 dst_h,
    const UINT8 *mask,
    UINT32 src_w,
    UINT32 src_h,
    SHENG_COLOR color,
    UINT8 opacity)
{
    UINT32 row;
    UINT32 col;

    if (!s || !s->pixels || !mask || dst_w == 0 || dst_h == 0 || src_w == 0 || src_h == 0 || opacity == 0) {
        return;
    }
    if (dst_w == src_w && dst_h == src_h) {
        sheng_surf_alpha_mask(s, x, y, mask, src_w, src_h, color, opacity);
        return;
    }

    for (row = 0; row < dst_h; row++) {
        INT32 py = y + (INT32)row;
        UINT32 sy_fp;
        UINT32 sy0;
        UINT32 sy1;
        UINT32 fy;
        SHENG_COLOR *dst_row;

        if (py < 0 || py >= (INT32)s->height) {
            continue;
        }
        sy_fp = (dst_h > 1U) ? ((row * (src_h - 1U) * 256U) / (dst_h - 1U)) : 0U;
        sy0 = sy_fp >> 8;
        sy1 = (sy0 + 1U < src_h) ? (sy0 + 1U) : sy0;
        fy = sy_fp & 255U;
        dst_row = s->pixels + (UINT32)py * s->width;

        for (col = 0; col < dst_w; col++) {
            INT32 px = x + (INT32)col;
            UINT32 sx_fp;
            UINT32 sx0;
            UINT32 sx1;
            UINT32 fx;
            UINT32 a00;
            UINT32 a10;
            UINT32 a01;
            UINT32 a11;
            UINT32 top_a;
            UINT32 bot_a;
            UINT32 a;

            if (px < 0 || px >= (INT32)s->width) {
                continue;
            }
            sx_fp = (dst_w > 1U) ? ((col * (src_w - 1U) * 256U) / (dst_w - 1U)) : 0U;
            sx0 = sx_fp >> 8;
            sx1 = (sx0 + 1U < src_w) ? (sx0 + 1U) : sx0;
            fx = sx_fp & 255U;

            a00 = mask[sy0 * src_w + sx0];
            a10 = mask[sy0 * src_w + sx1];
            a01 = mask[sy1 * src_w + sx0];
            a11 = mask[sy1 * src_w + sx1];

            top_a = (a00 * (256U - fx) + a10 * fx + 128U) >> 8;
            bot_a = (a01 * (256U - fx) + a11 * fx + 128U) >> 8;
            a = (top_a * (256U - fy) + bot_a * fy + 128U) >> 8;
            if (a == 0) {
                continue;
            }
            if (opacity < 255U) {
                a = (a * (UINT32)opacity + 127U) / 255U;
                if (a == 0) {
                    continue;
                }
            }
            dst_row[px] = blend255(dst_row[px], color, a);
        }
    }
}

/* [UTF-8 Decoder for ASCII + Middle Dot U+00B7] */
static UINT32 next_glyph_slot(const char **p)
{
    const UINT8 *s = (const UINT8 *)(*p);
    UINT8 c = s[0];

    if (c == 0) {
        return SHENG_FONT_GLYPH_COUNT;
    }
    /* UTF-8 U+00B7 middle dot: 0xC2 0xB7 */
    if (c == 0xC2U && s[1] == 0xB7U) {
        *p += 2;
        return SHENG_FONT_MIDDOT_IDX;
    }
    /* Skip other multi-byte UTF-8 sequences gracefully as '?' */
    if (c >= 0x80U) {
        (*p)++;
        while (((UINT8)(**p) & 0xC0U) == 0x80U) {
            (*p)++;
        }
        return (UINT32)('?' - 0x20U);
    }
    (*p)++;
    if (c < 0x20U || c > 0x7EU) {
        return (UINT32)('?' - 0x20U);
    }
    return (UINT32)(c - 0x20U);
}

/* [Anti-Aliased Inter Typography] */
UINT32 sheng_font_measure(SHENG_FONT_ID font_id, const char *utf8, INT32 tracking)
{
    const SHENG_FONT_BANK *bank;
    const char *p = utf8;
    UINT32 total = 0;
    UINT32 count = 0;

    if (!utf8 || font_id >= SHENG_FONT_BANK_COUNT) {
        return 0;
    }
    bank = &SHENG_FONT_BANKS[font_id];
    while (*p) {
        UINT32 slot = next_glyph_slot(&p);
        if (slot >= SHENG_FONT_GLYPH_COUNT) {
            break;
        }
        if (count > 0 && tracking > 0) {
            total += (UINT32)tracking;
        }
        total += SHENG_AA_GLYPHS[bank->glyph_start + slot].advance;
        count++;
    }
    return total;
}

INT32 sheng_font_cap_y(SHENG_FONT_ID font_id, INT32 box_y, INT32 box_h)
{
    const SHENG_FONT_BANK *bank;
    if (font_id >= SHENG_FONT_BANK_COUNT) {
        return box_y;
    }
    bank = &SHENG_FONT_BANKS[font_id];
    /* Place optical capital-letter vertical midpoint at box_y + box_h / 2. */
    return box_y + (box_h - (INT32)bank->cap_height) / 2 - (INT32)bank->cap_top;
}

static VOID draw_aa_glyph(
    SHENG_SURFACE *s,
    INT32 pen_x,
    INT32 line_y,
    const SHENG_AA_GLYPH *g,
    SHENG_COLOR fg)
{
    if (!g || g->width == 0 || g->height == 0) {
        return;
    }
    sheng_surf_alpha_mask(
        s,
        pen_x + (INT32)g->x_off,
        line_y + (INT32)g->y_off,
        SHENG_FONT_ALPHA + g->offset,
        g->width,
        g->height,
        fg,
        255U);
}

VOID sheng_surf_draw_inter(
    SHENG_SURFACE *s,
    INT32 x,
    INT32 y,
    const char *utf8,
    SHENG_FONT_ID font_id,
    INT32 tracking,
    SHENG_COLOR fg,
    INT32 max_width)
{
    const SHENG_FONT_BANK *bank;
    UINT32 full_w;
    UINT32 ellipsis_w = 0;
    INT32 limit = max_width;
    BOOLEAN truncate = FALSE;
    const char *p = utf8;
    INT32 pen_x = x;

    if (!s || !s->pixels || !utf8 || font_id >= SHENG_FONT_BANK_COUNT) {
        return;
    }
    bank = &SHENG_FONT_BANKS[font_id];

    if (max_width > 0) {
        full_w = sheng_font_measure(font_id, utf8, tracking);
        if ((INT32)full_w > max_width) {
            ellipsis_w = sheng_font_measure(font_id, "...", tracking);
            truncate = TRUE;
            limit = max_width - (INT32)ellipsis_w;
            if (limit < 0) {
                limit = 0;
            }
        }
    }

    while (*p) {
        UINT32 slot = next_glyph_slot(&p);
        const SHENG_AA_GLYPH *g;
        INT32 step;
        if (slot >= SHENG_FONT_GLYPH_COUNT) {
            break;
        }
        g = &SHENG_AA_GLYPHS[bank->glyph_start + slot];
        step = (INT32)g->advance + (tracking > 0 ? tracking : 0);
        if (truncate && (pen_x - x) + (INT32)g->advance > limit) {
            const SHENG_AA_GLYPH *dot = &SHENG_AA_GLYPHS[bank->glyph_start + (UINT32)('.' - 0x20U)];
            UINT32 d;
            for (d = 0; d < 3U; d++) {
                draw_aa_glyph(s, pen_x, y, dot, fg);
                pen_x += (INT32)dot->advance + (tracking > 0 ? tracking : 0);
            }
            return;
        }
        draw_aa_glyph(s, pen_x, y, g, fg);
        pen_x += step;
    }
}
