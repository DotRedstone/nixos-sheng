/* 整数抗锯齿图形、字形掩模和局部 GOP Blt 接口。 */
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

/* 深色主题的 Material 色彩角色。 */
#define MD_SURFACE                sheng_rgb(0x17, 0x15, 0x1d)
#define MD_CONTAINER              sheng_rgb(0x29, 0x26, 0x31)
#define MD_CONTAINER_HIGH         sheng_rgb(0x36, 0x32, 0x3f)
#define MD_ON_SURFACE             sheng_rgb(0xf1, 0xed, 0xf5)
#define MD_ON_VARIANT             sheng_rgb(0xcc, 0xc5, 0xd2)
#define MD_PRIMARY                sheng_rgb(0xd4, 0xba, 0xff)
#define MD_ON_PRIMARY             sheng_rgb(0x35, 0x14, 0x5c)
#define MD_PRIMARY_CONTAINER      sheng_rgb(0x4b, 0x30, 0x65)
#define MD_ON_PRIMARY_CONTAINER   sheng_rgb(0xef, 0xdc, 0xff)
#define MD_SECONDARY              sheng_rgb(0xe2, 0xbb, 0xce)
#define MD_ON_SECONDARY           sheng_rgb(0x43, 0x23, 0x36)
#define MD_TERTIARY               sheng_rgb(0xff, 0xb9, 0x93)
#define MD_OUTLINE                sheng_rgb(0x93, 0x8b, 0x9c)
#define MD_PRESSED                sheng_rgb(0xbc, 0xa2, 0xdb)
#define MD_ERROR_CONTAINER        sheng_rgb(0x64, 0x26, 0x34)
#define MD_ON_ERROR_CONTAINER     sheng_rgb(0xff, 0xda, 0xdf)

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
