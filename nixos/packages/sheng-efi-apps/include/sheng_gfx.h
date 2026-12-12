/*
 * Obsidian Glass high-DPI UEFI graphics & dirty-rectangle Blt surface engine.
 * Pure integer math (zero FP/NEON), 8-bit alpha blending for baked Inter fonts
 * and 4x supersampled vector icons, vertical micro-gradients, and radial halos.
 */
#ifndef SHENG_GFX_H
#define SHENG_GFX_H

#include "efi_min.h"
#include "sheng_input.h"
#include "sheng_ui_assets.h"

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

/* [Obsidian Glass Palette] */
#define SHENG_COL_BG                sheng_rgb(0, 0, 0)
#define SHENG_COL_EYEBROW           sheng_rgb(110, 123, 140)  /* #6E7B8C */
#define SHENG_COL_HEADING           sheng_rgb(244, 247, 251)  /* #F4F7FB */

/* Top Countdown Pill */
#define SHENG_COL_PILL_BG           sheng_rgb(14, 20, 29)     /* #0E141D */
#define SHENG_COL_PILL_BORDER       sheng_rgb(34, 46, 62)     /* #222E3E */
#define SHENG_COL_PILL_BORDER_ACT   sheng_rgb(48, 72, 102)
#define SHENG_COL_PILL_TRACK        sheng_rgb(26, 37, 53)

/* Unselected Hero & List Cards */
#define SHENG_COL_HERO_IDLE         sheng_rgb(11, 15, 22)     /* #0B0F16 */
#define SHENG_COL_HERO_IDLE_BORDER  sheng_rgb(29, 38, 52)     /* #1D2634 */

/* NixOS Hero Selected (Obsidian Ice Blue) */
#define SHENG_COL_NIX_TOP           sheng_rgb(20, 34, 54)     /* #142236 */
#define SHENG_COL_NIX_BOT           sheng_rgb(13, 22, 36)     /* #0D1624 */
#define SHENG_COL_NIX_BORDER        sheng_rgb(114, 180, 236)  /* #72B4EC */
#define SHENG_COL_NIX_SHEEN         sheng_rgb(140, 198, 245)
#define SHENG_COL_NIX_GLOW          sheng_rgb(46, 98, 158)
#define SHENG_COL_NIX_LOGO_LIGHT    sheng_rgb(126, 186, 228)  /* #7EBAE4 */
#define SHENG_COL_NIX_LOGO_DEEP     sheng_rgb(82, 119, 195)   /* #5277C3 */
#define SHENG_COL_NIX_SUB_SEL       sheng_rgb(156, 184, 214)
#define SHENG_COL_NIX_TAG_BG        sheng_rgb(22, 43, 68)
#define SHENG_COL_NIX_TAG_BORDER    sheng_rgb(72, 126, 180)

/* Android Hero Selected (Obsidian Mint Emerald) */
#define SHENG_COL_AND_TOP           sheng_rgb(16, 38, 32)     /* #102620 */
#define SHENG_COL_AND_BOT           sheng_rgb(11, 24, 21)     /* #0B1815 */
#define SHENG_COL_AND_BORDER        sheng_rgb(130, 214, 184)  /* #82D6B8 */
#define SHENG_COL_AND_SHEEN         sheng_rgb(150, 226, 198)
#define SHENG_COL_AND_GLOW          sheng_rgb(36, 118, 94)
#define SHENG_COL_AND_LOGO          sheng_rgb(130, 214, 184)  /* #82D6B8 */
#define SHENG_COL_AND_SUB_SEL       sheng_rgb(154, 200, 184)
#define SHENG_COL_AND_TAG_BG        sheng_rgb(18, 48, 40)
#define SHENG_COL_AND_TAG_BORDER    sheng_rgb(76, 156, 130)

/* Utility Dock */
#define SHENG_COL_DOCK_IDLE         sheng_rgb(11, 15, 21)     /* #0B0F15 */
#define SHENG_COL_DOCK_IDLE_BORDER  sheng_rgb(27, 35, 48)     /* #1B2330 */
#define SHENG_COL_DOCK_SEL_TOP      sheng_rgb(22, 34, 51)
#define SHENG_COL_DOCK_SEL_BOT      sheng_rgb(14, 22, 34)
#define SHENG_COL_DOCK_ICON_IDLE    sheng_rgb(126, 140, 158)
#define SHENG_COL_DOCK_TEXT_IDLE    sheng_rgb(186, 198, 214)

/* Neutral Typography & Badges */
#define SHENG_COL_TEXT_BRIGHT       sheng_rgb(244, 247, 251)  /* #F4F7FB */
#define SHENG_COL_TEXT_NORMAL       sheng_rgb(218, 226, 236)
#define SHENG_COL_TEXT_MUTED        sheng_rgb(122, 136, 154)
#define SHENG_COL_FOOTER_QUIET      sheng_rgb(94, 107, 124)   /* #5E6B7C */
#define SHENG_COL_TAG_IDLE_BG       sheng_rgb(17, 24, 34)
#define SHENG_COL_TAG_IDLE_BORDER   sheng_rgb(36, 48, 66)
#define SHENG_COL_TAG_IDLE_TEXT     sheng_rgb(128, 142, 160)

/* Error & Status Toast */
#define SHENG_COL_ERR_BG            sheng_rgb(44, 16, 22)
#define SHENG_COL_ERR_BORDER        sheng_rgb(204, 80, 96)
#define SHENG_COL_ERR_TEXT          sheng_rgb(248, 192, 198)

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

/* [Screen & Region Management] */
VOID sheng_gfx_fill_screen(SHENG_GFX *gfx, SHENG_COLOR color);
BOOLEAN sheng_gfx_begin_region(SHENG_GFX *gfx, UINT32 w, UINT32 h, SHENG_COLOR bg);
VOID sheng_gfx_commit_region(SHENG_GFX *gfx, UINT32 dst_x, UINT32 dst_y);

/* [Shape, Gradient & Halo Primitives] */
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
    UINT8 sheen_alpha);
VOID sheng_surf_circle(SHENG_SURFACE *s, INT32 cx, INT32 cy, INT32 radius, SHENG_COLOR color);
VOID sheng_surf_radial_glow(
    SHENG_SURFACE *s,
    INT32 cx,
    INT32 cy,
    INT32 radius,
    SHENG_COLOR glow_color,
    UINT8 max_alpha);

/* [8-bit Anti-Aliased Mask & Icon Blitting] */
VOID sheng_surf_alpha_mask(
    SHENG_SURFACE *s,
    INT32 x,
    INT32 y,
    const UINT8 *mask,
    UINT32 w,
    UINT32 h,
    SHENG_COLOR color,
    UINT8 opacity);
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
    UINT8 opacity);

/* [Anti-Aliased Inter Typography (pure integer 8-bit alpha blend)] */
UINT32 sheng_font_measure(SHENG_FONT_ID font_id, const char *utf8, INT32 tracking);
INT32 sheng_font_cap_y(SHENG_FONT_ID font_id, INT32 box_y, INT32 box_h);
VOID sheng_surf_draw_inter(
    SHENG_SURFACE *s,
    INT32 x,
    INT32 y,
    const char *utf8,
    SHENG_FONT_ID font_id,
    INT32 tracking,
    SHENG_COLOR fg,
    INT32 max_width);

#endif /* SHENG_GFX_H */
