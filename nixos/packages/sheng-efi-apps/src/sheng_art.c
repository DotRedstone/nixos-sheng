/* 分带绘制投影面片，2× 采样后原地缩小，复用局部 Blt 缓冲。 */
#include "sheng_gfx.h"

#define ART_BAND 32U
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

UINT32 sheng_art_scratch_pixels(UINT32 width)
{
    return width * ART_BAND * 4U;
}

static VOID draw_face(SHENG_SURFACE *s, const SHENG_ART_FACE *face,
                      const SHENG_ART_POINT *points, SHENG_COLOR color, INT32 y_offset)
{
    const SHENG_ART_POINT *poly = points + face->start;
    INT32 w = (INT32)s->width;
    INT32 low = (INT32)s->height, high = 0;
    /* 所有面均为凸多边形。坐标以半个采样像素为单位，对齐扫描线中心。 */
    INT32 x[32], y[32];
    for (UINT32 i = 0; i < face->count; i++) {
        x[i] = (poly[i].x * 2 * w + 500) / 1000;
        y[i] = (poly[i].y * 2 * w + 500) / 1000 - 2 * y_offset;
        INT32 row = y[i] / 2;
        if (row < low) low = row;
        if (row + 1 > high) high = row + 1;
    }
    if (low < 0) low = 0;
    if (high > (INT32)s->height) high = (INT32)s->height;
    for (INT32 row = low; row < high; row++) {
        INT32 scan = 2 * row + 1;
        INT32 left = w, right = 0;
        for (UINT32 i = 0, j = face->count - 1U; i < face->count; j = i++) {
            if ((y[i] > scan) == (y[j] > scan)) continue;
            UINT32 a = y[i] < y[j] ? i : j;
            UINT32 b = a == i ? j : i;
            INT32 crossing = x[a] + (INT32)((INT64)(scan-y[a]) * (x[b]-x[a]) / (y[b]-y[a]));
            INT32 pixel = (crossing + 1) / 2;
            if (pixel < left) left = pixel;
            if (pixel > right) right = pixel;
        }
        for (INT32 i = left; i < right; i++) s->pixels[row * w + i] = color;
    }
}

VOID sheng_art_draw(SHENG_GFX *gfx, const SHENG_RECT *r, BOOLEAN android)
{
    const SHENG_ART_FACE *faces = android ? SHENG_APERTURE_FACES : SHENG_STACK_FACES;
    const SHENG_ART_POINT *points = android ? SHENG_APERTURE_POINTS : SHENG_STACK_POINTS;
    const UINT8 (*rgb)[3] = android ? SHENG_APERTURE_RGB : SHENG_STACK_RGB;
    UINTN count = android ? COUNT(SHENG_APERTURE_FACES) : COUNT(SHENG_STACK_FACES);
    SHENG_COLOR palette[32];
    for (UINT32 i = 0; i < COUNT(palette); i++) {
        palette[i] = sheng_rgb(rgb[i][0], rgb[i][1], rgb[i][2]);
    }
    UINT32 w = (UINT32)r->w;
    for (UINT32 y = 0; y < w; y += ART_BAND) {
        UINT32 h = w - y < ART_BAND ? w - y : ART_BAND;
        if (!sheng_gfx_begin_region(gfx, 2*w, 2*h, MD_SURFACE)) return;
        SHENG_SURFACE *s = &gfx->surface;
        for (UINTN i = 0; i < count; i++) {
            draw_face(s, &faces[i], points, palette[faces[i].tone], (INT32)(2*y));
        }
        for (UINT32 j = 0; j < h; j++) {
            for (UINT32 i = 0; i < w; i++) {
                const SHENG_COLOR *a = s->pixels + 4*j*w + 2*i;
                const SHENG_COLOR *b = a + 2*w;
                s->pixels[j*w + i] = sheng_rgb(
                    (a[0].Red + a[1].Red + b[0].Red + b[1].Red + 2) / 4,
                    (a[0].Green + a[1].Green + b[0].Green + b[1].Green + 2) / 4,
                    (a[0].Blue + a[1].Blue + b[0].Blue + b[1].Blue + 2) / 4);
            }
        }
        s->width = w;
        s->height = h;
        sheng_gfx_commit_region(gfx, (UINT32)r->x, (UINT32)r->y + y);
    }
}
