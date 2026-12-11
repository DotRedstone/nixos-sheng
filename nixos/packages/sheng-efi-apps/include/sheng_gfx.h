/*
 * High-DPI dark-modern UEFI graphics & dirty-rectangle Blt surface engine.
 * Pure integer math (zero FP/NEON), anti-aliased rounded rectangles, and
 * clean integer-scaled 8x16 bitmap text rendering.
 */
#ifndef SHENG_GFX_H
#define SHENG_GFX_H

#include "efi_min.h"
#include "sheng_input.h"

#define SHENG_FONT_W 8U
#define SHENG_FONT_H 16U

/* [Color Helper (matches EFI_GRAPHICS_OUTPUT_BLT_PIXEL B,G,R,Reserved)] */
typedef EFI_GRAPHICS_OUTPUT_BLT_PIXEL SHENG_COLOR;

static inline SHENG_COLOR sheng_rgb(UINT8 r, UINT8 g, UINT8 b)
{
    SHENG_COLOR c;
    c.Blue = b;
    c.Green = g;
    c.Red = r;
    c.Reserved = 0;
    return c;
}

/* [Sheng Dark Modern Palette (aligned with sheng-fb-painter)] */
#define SHENG_COL_BG           sheng_rgb(0, 0, 0)
#define SHENG_COL_CARD_BG      sheng_rgb(17, 19, 23)
#define SHENG_COL_CARD_ALT     sheng_rgb(24, 28, 35)
#define SHENG_COL_CARD_SEL     sheng_rgb(20, 35, 54)
#define SHENG_COL_BORDER_NORM  sheng_rgb(38, 44, 54)
#define SHENG_COL_BORDER_SEL   sheng_rgb(82, 119, 195)
#define SHENG_COL_ACCENT       sheng_rgb(126, 186, 228)
#define SHENG_COL_ACCENT_BAR   sheng_rgb(96, 158, 224)
#define SHENG_COL_PILL_BG      sheng_rgb(22, 30, 42)
#define SHENG_COL_PILL_SEL_BG  sheng_rgb(30, 52, 82)
#define SHENG_COL_TEXT_BRIGHT  sheng_rgb(238, 241, 246)
#define SHENG_COL_TEXT_NORMAL  sheng_rgb(210, 215, 222)
#define SHENG_COL_TEXT_MUTED   sheng_rgb(140, 148, 160)
#define SHENG_COL_TEXT_SEL_SUB sheng_rgb(164, 192, 218)
#define SHENG_COL_ERR_BG       sheng_rgb(48, 18, 22)
#define SHENG_COL_ERR_BORDER   sheng_rgb(204, 78, 92)
#define SHENG_COL_ERR_TEXT     sheng_rgb(248, 188, 194)

/* [Local Composition Surface (reusable dirty-region buffer)] */
typedef struct {
    SHENG_COLOR *pixels;
    UINT32       capacity_pixels;
    UINT32       width;
    UINT32       height;
} SHENG_SURFACE;

/* [Output Backend (UEFI GOP Blt or Host Offscreen Preview)] */
typedef VOID (*SHENG_BLT_COMMIT_FN)(
    VOID *ctx,
    const SHENG_COLOR *buf,
    UINT32 dst_x,
    UINT32 dst_y,
    UINT32 w,
    UINT32 h,
    UINT32 stride_pixels);

typedef VOID (*SHENG_BLT_FILL_FN)(
    VOID *ctx,
    SHENG_COLOR color,
    UINT32 dst_x,
    UINT32 dst_y,
    UINT32 w,
    UINT32 h);

typedef struct {
    UINT32               screen_w;
    UINT32               screen_h;
    SHENG_SURFACE        surface;
    VOID                *backend_ctx;
    SHENG_BLT_COMMIT_FN  commit_fn;
    SHENG_BLT_FILL_FN    fill_fn;
} SHENG_GFX;

/* [Drawing Primitives] */
VOID sheng_gfx_fill_screen(SHENG_GFX *gfx, SHENG_COLOR color);
BOOLEAN sheng_gfx_begin_region(SHENG_GFX *gfx, UINT32 w, UINT32 h, SHENG_COLOR bg);
VOID sheng_gfx_commit_region(SHENG_GFX *gfx, UINT32 dst_x, UINT32 dst_y);

VOID sheng_surf_fill_rect(SHENG_SURFACE *s, INT32 x, INT32 y, INT32 w, INT32 h, SHENG_COLOR color);
VOID sheng_surf_round_rect(
    SHENG_SURFACE *s,
    INT32 x,
    INT32 y,
    INT32 w,
    INT32 h,
    INT32 radius,
    INT32 border_w,
    SHENG_COLOR fill,
    SHENG_COLOR border);

UINT32 sheng_text_width(const char *ascii, UINT32 scale);
VOID sheng_surf_draw_text(
    SHENG_SURFACE *s,
    INT32 x,
    INT32 y,
    const char *ascii,
    UINT32 scale,
    SHENG_COLOR fg,
    INT32 max_width);

#endif /* SHENG_GFX_H */
