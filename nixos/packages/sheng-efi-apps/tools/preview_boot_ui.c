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

static int compare_full(HOST_FB *fb, SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    size_t bytes = (size_t)fb->width*fb->height*sizeof(*fb->fb);
    SHENG_COLOR *partial = malloc(bytes);
    if (!partial) return 1;
    memcpy(partial, fb->fb, bytes);
    sheng_ui_draw_full(gfx, ui);
    int mismatch = memcmp(partial, fb->fb, bytes) != 0;
    free(partial);
    if (mismatch) fputs("Partial redraw differs from full composition\n", stderr);
    return mismatch;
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

/* 覆盖 BLS 标题接近字段上限且须跨页选择的恢复场景。 */
static void populate_long_catalog(SHENG_BLS_CATALOG *cat)
{
    sheng_bls_catalog_init(cat);
    for (UINT32 i = 0; i < SHENG_BLS_MAX_ENTRIES; i++) {
        SHENG_BLS_ENTRY *e = &cat->nixos_entries[i];
        e->has_gen_num = TRUE;
        e->gen_num = SHENG_BLS_MAX_ENTRIES - i;
        snprintf(e->filename, sizeof(e->filename), "nixos-generation-%u.conf", (unsigned)e->gen_num);
        snprintf(e->title, sizeof(e->title), "NixOS Generation %u", (unsigned)e->gen_num);
        strcpy(e->version, "7.3.0");
    }
    strcpy(cat->nixos_entries[1].title,
           "NixOS recovery generation with an alternate display configuration and the previous kernel");
    strcpy(cat->default_entry, "nixos-generation-48.conf");
    cat->nixos_total = cat->nixos_count = SHENG_BLS_MAX_ENTRIES;
    sheng_bls_finalize(cat);
}

int main(int argc, char **argv)
{
    const char *main_ppm = (argc > 1) ? argv[1] : "boot-ui-main.ppm";
    const char *android_ppm = (argc > 2) ? argv[2] : "boot-ui-android.ppm";
    const char *gen_ppm = (argc > 3) ? argv[3] : "boot-ui-generations.ppm";
    const UINT32 W = argc > 4 ? (UINT32)strtoul(argv[4], NULL, 10) : 3048U;
    const UINT32 H = argc > 5 ? (UINT32)strtoul(argv[5], NULL, 10) : 2032U;
    if (!W || W > 8192 || !H || H > 8192) return 1;
    HOST_FB hfb;
    SHENG_BLS_CATALOG cat;
    SHENG_BLS_ENTRY debian;
    SHENG_BLS_DISCOVERY show_debian = {&debian, 1, 0};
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

    if (argc > 6 && strcmp(argv[6], "--long-catalog") == 0) {
        populate_long_catalog(&cat);
    } else {
        populate_sample_catalog(&cat);
    }
    const char *scenario = argc > 6 ? argv[6] : "";
    if (!strcmp(scenario, "--multiboot") || !strcmp(scenario, "--debian-android")) {
        const char entry[] = "title Debian\narchitecture aa64\nlinux /EFI/Debian/linux\n";
        if (!strcmp(scenario, "--debian-android")) sheng_bls_catalog_init(&cat);
        show_debian.count = sheng_bls_parse_entry_buf(&debian, "debian-13.conf", entry, sizeof(entry)-1);
    }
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

    /* 默认系统与运行中的倒计时。 */
    ui.view = SHENG_VIEW_MAIN;
    ui.selected = 0;
    ui.countdown_active = TRUE;
    ui.countdown_secs = 3U;
    ui.nested_mode = FALSE;
    cat.android_a_configured = TRUE;
    sheng_ui_set_systems(&ui, &cat, &show_debian);
    sheng_ui_build_cards(&ui, &cat);
    sheng_ui_draw_full(&gfx, &ui);
    rc |= write_ppm(main_ppm, &hfb);
    if (!strcmp(scenario, "--debian-android")) {
        /* 超长标题和键盘焦点只能改变本侧标题框宽度内的像素。 */
        size_t bytes = (size_t)W * H * sizeof(*hfb.fb);
        SHENG_COLOR *normal = malloc(bytes);
        if (!normal) { rc = 1; goto finish; }
        memcpy(normal, hfb.fb, bytes);
        memset(debian.title, 'W', sizeof(debian.title)-1);
        debian.title[sizeof(debian.title)-1] = 0;
        ui.keyboard_focus = TRUE;
        sheng_ui_draw_full(&gfx, &ui);
        SHENG_RECT title = ui.card_rects[0];
        size_t changed = 0;
        for (size_t i = 0; i < (size_t)W * H; i++) {
            if (!memcmp(normal+i, hfb.fb+i, sizeof(*normal))) continue;
            INT32 x = (INT32)(i % W);
            if (x < title.x || x >= title.x + title.w) rc = 1;
            changed++;
        }
        if (!changed) rc = 1;
        free(normal);
    }
    if (show_debian.count) goto finish;

    /* 用事件循环的局部路径分别复现倒计时、实体键焦点和触屏按压。 */
    ui.countdown_active = FALSE;
    sheng_ui_draw_timer(&gfx, &ui);
    ui.selected = 1;
    ui.keyboard_focus = TRUE;
    sheng_ui_draw_focus(&gfx, &ui, 1);
    rc |= write_ppm(android_ppm, &hfb);
    rc |= compare_full(&hfb, &gfx, &ui);

    ui.keyboard_focus = FALSE;
    sheng_ui_draw_focus(&gfx, &ui, 1);
    ui.pressed_card = 1;
    SHENG_RECT touch = ui.card_rects[1];
    ui.press_x = touch.x+touch.w/2;
    ui.press_y = touch.y+touch.h/2;
    for (ui.press_frame = 0; ui.press_frame <= SHENG_UI_TOUCH_LAST_FRAME; ui.press_frame++) {
        sheng_ui_draw_touch(&gfx, &ui, 1);
        rc |= compare_full(&hfb, &gfx, &ui);
    }
    if (argc > 7) rc |= write_ppm(argv[7], &hfb);
    ui.pressed_card = -1;
    sheng_ui_draw_touch(&gfx, &ui, 1);
    rc |= compare_full(&hfb, &gfx, &ui);

    /* 3. Generations subpage: Generation 41 selected, Generation 42 marked as the default. */
    ui.view = SHENG_VIEW_GENERATIONS;
    UINT32 page = argc > 8 ? (UINT32)strtoul(argv[8], NULL, 10) : 1;
    if (!page || page > ui.gen_total_pages) page = 1;
    ui.gen_page = page-1;
    ui.keyboard_focus = FALSE;
    UINT32 first = ui.gen_page*ui.per_page;
    ui.gen_entry = first+1 < cat.nixos_count ? first+1 : first;
    ui.selected = 0;
    sheng_ui_build_cards(&ui, &cat);
    sheng_ui_draw_full(&gfx, &ui);
    rc |= write_ppm(gen_ppm, &hfb);

finish:
    free(gfx.surface.pixels);
    free(hfb.fb);
    return rc;
}
