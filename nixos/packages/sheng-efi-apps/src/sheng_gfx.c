/*
 * Pure-integer anti-aliased rounded-card & bitmap-font surface renderer.
 * Renders only local dirty regions into a reusable scratch surface and commits
 * via GOP Blt (EfiBltBufferToVideo / EfiBltVideoFill).
 */
#include "sheng_gfx.h"
#include "sheng_font8x16.h"

/* [Integer Alpha Blend (alpha in 0..16)] */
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
    out.Blue = (UINT8)(((UINT32)fg.Blue * alpha + (UINT32)bg.Blue * inv + 8U) >> 4);
    out.Green = (UINT8)(((UINT32)fg.Green * alpha + (UINT32)bg.Green * inv + 8U) >> 4);
    out.Red = (UINT8)(((UINT32)fg.Red * alpha + (UINT32)bg.Red * inv + 8U) >> 4);
    out.Reserved = 0;
    return out;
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

/* [4x4 Subpixel-Antialiased Rounded Rectangle with Border] */
static VOID draw_corner_aa(
    SHENG_SURFACE *s,
    INT32 px_base,
    INT32 py_base,
    INT32 radius,
    INT32 border_w,
    BOOLEAN flip_x,
    BOOLEAN flip_y,
    SHENG_COLOR fill,
    SHENG_COLOR border)
{
    /* Work in quarter-pixel units (1 pixel = 4 units; subpixel centers at +1,+3,+5,+7 in /8,
     * scaled by 2 -> subpixel offsets 1,3,5,7 inside [0..8] for each pixel!). */
    INT32 r_outer_8 = radius * 8;
    INT32 r_inner_8 = (radius > border_w) ? ((radius - border_w) * 8) : 0;
    INT64 r_outer_sq = (INT64)r_outer_8 * (INT64)r_outer_8;
    INT64 r_inner_sq = (INT64)r_inner_8 * (INT64)r_inner_8;
    INT32 dy;
    INT32 dx;

    for (dy = 0; dy < radius; dy++) {
        INT32 py = flip_y ? (py_base + (radius - 1 - dy)) : (py_base + dy);
        if (py < 0 || py >= (INT32)s->height) {
            continue;
        }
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

            /* Distance from corner arc center (radius, radius) in top-left canonical coords. */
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
                    out_col = blend16(out_col, fill, inner_cov);
                }
            } else {
                out_col = blend16(bg, fill, outer_cov);
            }
            s->pixels[(UINT32)py * s->width + (UINT32)px] = out_col;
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
            sheng_surf_fill_rect(s, x + bw, y + bw, w - 2 * bw, h - 2 * bw, fill);
        } else {
            sheng_surf_fill_rect(s, x, y, w, h, fill);
        }
        return;
    }

    /* Fast flat regions: center vertical band, left/right side bands, and flat borders. */
    sheng_surf_fill_rect(s, x + r, y + bw, w - 2 * r, h - 2 * bw, fill);
    sheng_surf_fill_rect(s, x + bw, y + r, r - bw, h - 2 * r, fill);
    sheng_surf_fill_rect(s, x + w - r, y + r, r - bw, h - 2 * r, fill);

    if (bw > 0) {
        sheng_surf_fill_rect(s, x + r, y, w - 2 * r, bw, border);
        sheng_surf_fill_rect(s, x + r, y + h - bw, w - 2 * r, bw, border);
        sheng_surf_fill_rect(s, x, y + r, bw, h - 2 * r, border);
        sheng_surf_fill_rect(s, x + w - bw, y + r, bw, h - 2 * r, border);
    }

    /* Four smooth 4x4 antialiased corners. */
    draw_corner_aa(s, x,         y,         r, bw, FALSE, FALSE, fill, border);
    draw_corner_aa(s, x + w - r, y,         r, bw, TRUE,  FALSE, fill, border);
    draw_corner_aa(s, x,         y + h - r, r, bw, FALSE, TRUE,  fill, border);
    draw_corner_aa(s, x + w - r, y + h - r, r, bw, TRUE,  TRUE,  fill, border);
}

/* [Crisp Integer-Scaled 8x16 Text Rendering] */
UINT32 sheng_text_width(const char *ascii, UINT32 scale)
{
    UINT32 len = 0;
    if (!ascii || scale == 0) {
        return 0;
    }
    while (*ascii++) {
        len++;
    }
    return len * SHENG_FONT_W * scale;
}

static VOID draw_glyph(SHENG_SURFACE *s, INT32 x, INT32 y, char ch, UINT32 scale, SHENG_COLOR fg)
{
    UINT8 code = (UINT8)ch;
    const UINT8 *glyph;
    UINT32 row;
    UINT32 col;
    UINT32 sy;
    UINT32 sx;

    if (code < 0x20U || code > 0x7EU) {
        code = (UINT8)'?';
    }
    glyph = SHENG_FONT_8X16[code - 0x20U];

    for (row = 0; row < SHENG_FONT_H; row++) {
        UINT8 bits = glyph[row];
        if (bits == 0) {
            continue;
        }
        for (sy = 0; sy < scale; sy++) {
            INT32 py = y + (INT32)(row * scale + sy);
            SHENG_COLOR *row_ptr;
            if (py < 0 || py >= (INT32)s->height) {
                continue;
            }
            row_ptr = s->pixels + (UINT32)py * s->width;
            for (col = 0; col < SHENG_FONT_W; col++) {
                if ((bits & (UINT8)(0x80U >> col)) == 0) {
                    continue;
                }
                for (sx = 0; sx < scale; sx++) {
                    INT32 px = x + (INT32)(col * scale + sx);
                    if (px >= 0 && px < (INT32)s->width) {
                        row_ptr[px] = fg;
                    }
                }
            }
        }
    }
}

VOID sheng_surf_draw_text(
    SHENG_SURFACE *s,
    INT32 x,
    INT32 y,
    const char *ascii,
    UINT32 scale,
    SHENG_COLOR fg,
    INT32 max_width)
{
    INT32 cur_x = x;
    INT32 step;
    UINT32 total_chars = 0;
    UINT32 max_chars = 0;
    UINT32 i;
    const char *p;

    if (!s || !s->pixels || !ascii || scale == 0) {
        return;
    }

    step = (INT32)(SHENG_FONT_W * scale);
    p = ascii;
    while (*p++) {
        total_chars++;
    }

    if (max_width > 0) {
        max_chars = (UINT32)(max_width / step);
        if (max_chars == 0) {
            return;
        }
    }

    if (max_width > 0 && total_chars > max_chars) {
        UINT32 keep = (max_chars > 3U) ? (max_chars - 3U) : max_chars;
        for (i = 0; i < keep; i++) {
            draw_glyph(s, cur_x, y, ascii[i], scale, fg);
            cur_x += step;
        }
        if (max_chars > 3U) {
            draw_glyph(s, cur_x, y, '.', scale, fg);
            draw_glyph(s, cur_x + step, y, '.', scale, fg);
            draw_glyph(s, cur_x + 2 * step, y, '.', scale, fg);
        }
        return;
    }

    for (i = 0; i < total_chars; i++) {
        draw_glyph(s, cur_x, y, ascii[i], scale, fg);
        cur_x += step;
    }
}
