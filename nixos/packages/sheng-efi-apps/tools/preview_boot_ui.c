/* 与 EFI 共用字体、几何和局部绘制路径的主机预览。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sheng_gfx.h"
#include "sheng_bls.h"
#include "sheng_ui.h"

typedef struct {
    UINT32       width;
    UINT32       height;
    SHENG_COLOR *fb;
} HOST_FB;

static VOID host_commit_rect(
    VOID *ctx,
    const SHENG_COLOR *buf,
    UINT32 dst_x,
    UINT32 dst_y,
    UINT32 w,
    UINT32 h,
    UINT32 stride_pixels)
{
    HOST_FB *hfb = (HOST_FB *)ctx;
    UINT32 row;
    for (row = 0; row < h && dst_y + row < hfb->height; row++) {
        UINT32 copy_w = (dst_x + w <= hfb->width) ? w : (hfb->width - dst_x);
        memcpy(hfb->fb + (size_t)(dst_y + row) * hfb->width + dst_x,
               buf + (size_t)row * stride_pixels,
               (size_t)copy_w * sizeof(SHENG_COLOR));
    }
}

static VOID host_fill_rect(
    VOID *ctx,
    SHENG_COLOR color,
    UINT32 dst_x,
    UINT32 dst_y,
    UINT32 w,
    UINT32 h)
{
    HOST_FB *hfb = (HOST_FB *)ctx;
    UINT32 row;
    UINT32 col;
    for (row = 0; row < h && dst_y + row < hfb->height; row++) {
        SHENG_COLOR *p = hfb->fb + (size_t)(dst_y + row) * hfb->width + dst_x;
        for (col = 0; col < w && dst_x + col < hfb->width; col++) {
            p[col] = color;
        }
    }
}

static int write_ppm(const char *path, const HOST_FB *hfb)
{
    FILE *fp = fopen(path, "wb");
    UINT8 *row_rgb;
    UINT32 y;
    UINT32 x;

    if (!fp) {
        perror(path);
        return 1;
    }
    fprintf(fp, "P6\n%u %u\n255\n", hfb->width, hfb->height);
    row_rgb = (UINT8 *)malloc((size_t)hfb->width * 3U);
    if (!row_rgb) {
        fclose(fp);
        return 1;
    }
    for (y = 0; y < hfb->height; y++) {
        const SHENG_COLOR *src = hfb->fb + (size_t)y * hfb->width;
        for (x = 0; x < hfb->width; x++) {
            row_rgb[3U * x + 0U] = src[x].Red;
            row_rgb[3U * x + 1U] = src[x].Green;
            row_rgb[3U * x + 2U] = src[x].Blue;
        }
        fwrite(row_rgb, 1, (size_t)hfb->width * 3U, fp);
    }
    free(row_rgb);
    fclose(fp);
    return 0;
}

static void populate_sample_catalog(SHENG_BLS_CATALOG *cat)
{
    static const char loader_conf[] =
        "default nixos-sheng-generation-42.conf\n"
        "timeout 3\n"
        "console-mode keep\n";
    static const char *const entries[][2] = {
        {
            "nixos-sheng-generation-42.conf",
            "title NixOS Generation 42\nversion 42\nsort-key nixos-sheng-generation\nlinux /EFI/NixOS/sheng-7.3.0/linux\n"
        },
        {
            "nixos-sheng-generation-41.conf",
            "title NixOS Generation 41\nversion 41\nsort-key nixos-sheng-generation\nlinux /EFI/NixOS/sheng-7.3.0/linux\n"
        },
        {
            "nixos-sheng-generation-40.conf",
            "title NixOS Generation 40\nversion 40\nsort-key nixos-sheng-generation\nlinux /EFI/NixOS/sheng-7.3.0/linux\n"
        },
        {
            "nixos-sheng-7.3.0-125eb0c0bfb52e1c.conf",
            "title NixOS Sheng (7.3.0-125eb0c0bfb52e1c)\nversion 7.3.0-125eb0c0bfb52e1c\nsort-key nixos-sheng\nlinux /EFI/NixOS/sheng-7.3.0/linux\n"
        },
        {
            "sheng-android-a.conf",
            "title Android A (Direct)\nsort-key sheng-android-a\nefi /EFI/sheng/android-a.efi\n"
        },
        {
            "sheng-boot-ui.conf",
            "title Sheng Boot UI\nefi /EFI/sheng/sheng-boot-ui.efi\n"
        }
    };
    size_t i;

    sheng_bls_catalog_init(cat);
    sheng_bls_parse_loader_conf(cat, loader_conf, strlen(loader_conf));
    for (i = 0; i < sizeof(entries) / sizeof(entries[0]); i++) {
        SHENG_BLS_ENTRY e;
        if (sheng_bls_parse_entry_buf(&e, entries[i][0], entries[i][1], strlen(entries[i][1])) && e.is_nixos) {
            cat->nixos_entries[cat->nixos_count++] = e;
        }
    }
    sheng_bls_finalize(cat);
}

int main(int argc, char **argv)
{
    const char *main_ppm = (argc > 1) ? argv[1] : "boot-ui-main.ppm";
    const char *android_ppm = (argc > 2) ? argv[2] : "boot-ui-android.ppm";
    const char *gen_ppm = (argc > 3) ? argv[3] : "boot-ui-generations.ppm";
    const UINT32 W = 3048U;
    const UINT32 H = 2032U;
    HOST_FB hfb;
    SHENG_BLS_CATALOG cat;
    SHENG_UI_STATE ui;
    SHENG_GFX gfx;
    UINT32 scratch_px;
    int rc = 0;

    hfb.width = W;
    hfb.height = H;
    hfb.fb = (SHENG_COLOR *)calloc((size_t)W * H, sizeof(SHENG_COLOR));
    if (!hfb.fb) {
        return 1;
    }

    populate_sample_catalog(&cat);
    memset(&ui, 0, sizeof(ui));
    sheng_ui_compute_layout(&ui, W, H);
    scratch_px = sheng_ui_required_scratch_pixels(&ui);

    gfx.screen_w = W;
    gfx.screen_h = H;
    gfx.surface.pixels = (SHENG_COLOR *)malloc((size_t)scratch_px * sizeof(SHENG_COLOR));
    if (!gfx.surface.pixels) {
        free(hfb.fb);
        return 1;
    }
    gfx.surface.capacity_pixels = scratch_px;
    gfx.surface.width = 0;
    gfx.surface.height = 0;
    gfx.backend_ctx = &hfb;
    gfx.commit_fn = host_commit_rect;
    gfx.fill_fn = host_fill_rect;

    /* 1. Main view: NixOS Hero selected, 3s countdown active. */
    ui.view = SHENG_VIEW_MAIN;
    ui.selected = 0;
    ui.countdown_active = TRUE;
    ui.countdown_secs = 3U;
    ui.countdown_total_secs = 3U;
    ui.touch_available = TRUE;
    ui.nested_mode = FALSE;
    sheng_ui_build_cards(&ui, &cat);
    sheng_ui_draw_full(&gfx, &ui);
    rc |= write_ppm(main_ppm, &hfb);

    /* 2. Main view: Android Hero selected (partial dirty-rect update test!). */
    ui.countdown_active = FALSE;
    ui.selected = 1;
    ui.keyboard_focus = TRUE;
    sheng_ui_draw_pill(&gfx, &ui);
    sheng_ui_draw_card(&gfx, &ui, 0);
    sheng_ui_draw_card(&gfx, &ui, 1);
    rc |= write_ppm(android_ppm, &hfb);

    /* 与全量合成逐像素比较，覆盖旧焦点擦除及倒计时进度条清除。 */
    size_t frame_bytes = (size_t)W * H * sizeof(*hfb.fb);
    SHENG_COLOR *partial = malloc(frame_bytes);
    if (!partial) {
        rc = 1;
    } else {
        memcpy(partial, hfb.fb, frame_bytes);
        sheng_ui_draw_full(&gfx, &ui);
        if (memcmp(partial, hfb.fb, frame_bytes) != 0) {
            fputs("Partial redraw differs from full composition\n", stderr);
            rc = 1;
        }
        free(partial);
    }

    /* 3. Generations subpage: Generation 41 selected, Generation 42 marked as the default. */
    ui.view = SHENG_VIEW_GENERATIONS;
    ui.gen_page = 0;
    ui.selected = 1;
    sheng_ui_build_cards(&ui, &cat);
    sheng_ui_draw_full(&gfx, &ui);
    rc |= write_ppm(gen_ppm, &hfb);

    free(gfx.surface.pixels);
    free(hfb.fb);
    return rc;
}
