/* 主菜单与世代列表共用布局几何、触摸热区和局部合成缓冲。 */
#include "sheng_ui.h"

/* [Small Freestanding String Formatting Helpers] */
static VOID ui_strcpy(char *dst, UINTN cap, const char *src)
{
    UINTN i = 0;
    if (!dst || cap == 0) {
        return;
    }
    if (src) {
        while (src[i] && i + 1 < cap) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static VOID ui_strcat(char *dst, UINTN cap, const char *src)
{
    UINTN len = 0;
    UINTN i = 0;
    if (!dst || cap == 0 || !src) {
        return;
    }
    while (dst[len] && len + 1 < cap) {
        len++;
    }
    while (src[i] && len + 1 < cap) {
        dst[len++] = src[i++];
    }
    dst[len] = '\0';
}

static VOID ui_strcat_u32(char *dst, UINTN cap, UINT32 val)
{
    char tmp[16];
    char rev[16];
    UINTN n = 0;
    UINTN i;

    if (val == 0) {
        ui_strcat(dst, cap, "0");
        return;
    }
    while (val > 0 && n < 15) {
        tmp[n++] = (char)('0' + (val % 10U));
        val /= 10U;
    }
    for (i = 0; i < n; i++) {
        rev[i] = tmp[n - 1 - i];
    }
    rev[n] = '\0';
    ui_strcat(dst, cap, rev);
}

static const UINT8 *lookup_dock_icon(SHENG_DOCK_ICON_ID id)
{
    switch (id) {
    case SHENG_DOCK_ICON_GENERATIONS: return SHENG_ICON_GENERATIONS;
    case SHENG_DOCK_ICON_UBOOT:       return SHENG_ICON_UBOOT;
    case SHENG_DOCK_ICON_REBOOT:      return SHENG_ICON_REBOOT;
    case SHENG_DOCK_ICON_BACK:        return SHENG_ICON_BACK;
    default:                          return NULL;
    }
}

/* [Dynamic Responsive Layout Calculation] */
VOID sheng_ui_compute_layout(SHENG_UI_STATE *ui, UINT32 screen_w, UINT32 screen_h)
{
    UINT32 header_gap;
    UINT32 dock_gap_top;
    UINT32 footer_gap;
    UINT32 main_total_h;

    if (!ui) {
        return;
    }

    ui->screen_h = screen_h;
    if (screen_h >= 1800U && screen_w >= 2200U) {
        ui->compact_mode = FALSE;
        ui->font_display = SHENG_FONT_DISPLAY;
        ui->font_title = SHENG_FONT_TITLE;
        ui->font_body = SHENG_FONT_BODY;
        ui->font_caption = SHENG_FONT_LABEL;
        ui->panel_w = screen_w > 2624U ? 2448U : screen_w - 176U;
        ui->header_h = 200U;
        header_gap = 68U;
        ui->hero_gap = 36U;
        ui->hero_w = (ui->panel_w - ui->hero_gap) / 2U;
        ui->hero_h = 600U;
        ui->hero_radius = 68U;
        ui->logo_size = 168U;
        dock_gap_top = 32U;
        ui->dock_h = 144U;
        ui->dock_gap = 28U;
        ui->dock_icon_size = SHENG_DOCK_ICON_SIZE;
        ui->pill_w = 472U;
        ui->pill_h = 112U;
        ui->back_pill_w = 226U;
        ui->back_pill_h = 120U;
        ui->gen_row_h = 172U;
        ui->gen_row_gap = 12U;
        ui->gen_row_radius = 32U;
        ui->gen_pager_w = 480U;
        ui->gen_pager_h = 108U;
        footer_gap = 70U;
        ui->footer_h = 96U;
        ui->border_sel_w = 6U;
    } else {
        /* Compact <1800px display profile */
        UINT32 margin_x = (screen_w > 960U) ? 80U : 32U;
        ui->compact_mode = TRUE;
        ui->font_display = SHENG_FONT_BODY;
        ui->font_title = SHENG_FONT_COMPACT_TITLE;
        ui->font_body = SHENG_FONT_CAPTION;
        ui->font_caption = SHENG_FONT_MICRO;

        ui->panel_w = (screen_w > 2U * margin_x) ? (screen_w - 2U * margin_x) : screen_w;
        if (ui->panel_w > 1180U) {
            ui->panel_w = 1180U;
        }
        ui->header_h = 84U;
        header_gap = 36U;

        ui->hero_gap = 28U;
        ui->hero_w = (ui->panel_w > ui->hero_gap) ? ((ui->panel_w - ui->hero_gap) / 2U) : (ui->panel_w / 2U);
        ui->hero_h = (screen_h >= 960U) ? 420U : 300U;
        ui->hero_radius = 26U;
        ui->logo_size = (screen_h >= 960U) ? 112U : 84U;

        dock_gap_top = 32U;
        ui->dock_h = 72U;
        ui->dock_gap = 18U;
        ui->dock_icon_size = 24U;

        ui->pill_w = 248U;
        ui->pill_h = 58U;

        ui->back_pill_w = 136U;
        ui->back_pill_h = 54U;
        ui->gen_row_h = 86U;
        ui->gen_row_gap = 12U;
        ui->gen_row_radius = 18U;
        ui->gen_pager_w = 280U;
        ui->gen_pager_h = 56U;

        footer_gap = 32U;
        ui->footer_h = 48U;
        ui->border_sel_w = 2U;
        if (screen_h < 768U) {
            header_gap = 20U;
            footer_gap = 20U;
            dock_gap_top = 16U;
            ui->hero_h = 256U;
            ui->header_h = 66U;
            ui->gen_row_h = 64U;
            ui->gen_row_gap = 6U;
        }
    }

    ui->pill_radius = ui->pill_h / 2U;
    ui->panel_x = (screen_w > ui->panel_w) ? ((screen_w - ui->panel_w) / 2U) : 0U;

    /* Center main Dual-OS Hero + Utility Dock composition vertically. */
    main_total_h = ui->header_h + header_gap + ui->hero_h + dock_gap_top + ui->dock_h + footer_gap + ui->footer_h;
    ui->header_y = (screen_h > main_total_h) ? ((screen_h - main_total_h) / 2U) : 20U;
    ui->hero_y = ui->header_y + ui->header_h + header_gap;
    ui->dock_y = ui->hero_y + ui->hero_h + dock_gap_top;
    ui->footer_y = ui->dock_y + ui->dock_h + footer_gap;

    ui->pill_x = ui->panel_x + ui->panel_w - ui->pill_w;
    ui->pill_y = ui->header_y + (ui->header_h - ui->pill_h) / 2U;
}

UINT32 sheng_ui_required_scratch_pixels(const SHENG_UI_STATE *ui)
{
    UINT32 max_px = 0;
    UINT32 cand;

    if (!ui) {
        return 0;
    }
    cand = ui->hero_w * ui->hero_h;
    if (cand > max_px) max_px = cand;

    cand = ui->panel_w * ui->header_h;
    if (cand > max_px) max_px = cand;

    cand = ui->panel_w * ui->gen_row_h;
    if (cand > max_px) max_px = cand;

    cand = ui->panel_w * ui->dock_h;
    if (cand > max_px) max_px = cand;

    cand = ui->panel_w * ui->footer_h;
    if (cand > max_px) max_px = cand;

    return max_px;
}

/* [Build Interactive Cards & Exact Touch Hit-Rectangles] */
VOID sheng_ui_build_cards(SHENG_UI_STATE *ui, const SHENG_BLS_CATALOG *cat)
{
    UINT32 n = 0;
    UINT32 i;

    if (!ui || !cat) {
        return;
    }

    for (i = 0; i < SHENG_UI_MAX_CARDS; i++) {
        ui->card_rects[i].x = 0;
        ui->card_rects[i].y = 0;
        ui->card_rects[i].w = 0;
        ui->card_rects[i].h = 0;
    }

    ui->gen_total_count = cat->nixos_count;
    ui->gen_total_pages = (cat->nixos_count == 0)
        ? 1U
        : ((cat->nixos_count + SHENG_UI_GEN_PER_PAGE - 1U) / SHENG_UI_GEN_PER_PAGE);

    if (ui->view == SHENG_VIEW_MAIN) {
        SHENG_UI_CARD *c;
        UINT32 dock_count = ui->nested_mode ? 2U : 3U;
        UINT32 dock_item_w;
        UINT32 dock_idx = 0;

        /* Card 0: Left Hero — NixOS */
        c = &ui->cards[n];
        c->action = SHENG_CARD_BOOT_DEFAULT_NIXOS;
        c->style = SHENG_CARD_STYLE_HERO_NIXOS;
        c->icon_id = SHENG_DOCK_ICON_NONE;
        c->entry_idx = cat->default_nixos_idx;
        c->is_active_gen = TRUE;
        ui_strcpy(c->title, sizeof(c->title), "NixOS");
        if (cat->default_nixos_idx >= 0 && (UINT32)cat->default_nixos_idx < cat->nixos_count) {
            const SHENG_BLS_ENTRY *def = &cat->nixos_entries[cat->default_nixos_idx];
            if (def->has_gen_num) {
                ui_strcpy(c->subtitle, sizeof(c->subtitle), "Generation ");
                ui_strcat_u32(c->subtitle, sizeof(c->subtitle), (UINT32)def->gen_num);
            } else {
                ui_strcpy(c->subtitle, sizeof(c->subtitle), def->title);
            }
        } else {
            ui_strcpy(c->subtitle, sizeof(c->subtitle), "Default systemd-boot entry");
        }
        ui_strcpy(c->badge, sizeof(c->badge), "Default");
        ui->card_rects[n].x = (INT32)ui->panel_x;
        ui->card_rects[n].y = (INT32)ui->hero_y;
        ui->card_rects[n].w = (INT32)ui->hero_w;
        ui->card_rects[n].h = (INT32)ui->hero_h;
        n++;

        /* Card 1: Right Hero — Android */
        c = &ui->cards[n];
        c->action = SHENG_CARD_BOOT_ANDROID_A;
        c->style = SHENG_CARD_STYLE_HERO_ANDROID;
        c->icon_id = SHENG_DOCK_ICON_NONE;
        c->entry_idx = -1;
        c->is_active_gen = FALSE;
        ui_strcpy(c->title, sizeof(c->title), "Android");
        if (ui->nested_mode) {
            ui_strcpy(c->subtitle, sizeof(c->subtitle), "On next reboot");
        } else {
            ui_strcpy(c->subtitle, sizeof(c->subtitle), "Direct boot");
        }
        ui_strcpy(c->badge, sizeof(c->badge), "Slot A");
        ui->card_rects[n].x = (INT32)(ui->panel_x + ui->hero_w + ui->hero_gap);
        ui->card_rects[n].y = (INT32)ui->hero_y;
        ui->card_rects[n].w = (INT32)ui->hero_w;
        ui->card_rects[n].h = (INT32)ui->hero_h;
        n++;

        dock_item_w = (ui->panel_w - (dock_count - 1U) * ui->dock_gap) / dock_count;

        /* Dock 0: Generations (N) */
        c = &ui->cards[n];
        c->action = SHENG_CARD_OPEN_GENERATIONS;
        c->style = SHENG_CARD_STYLE_DOCK;
        c->icon_id = SHENG_DOCK_ICON_GENERATIONS;
        c->entry_idx = -1;
        c->is_active_gen = FALSE;
        ui_strcpy(c->title, sizeof(c->title), "Generations");
        if (cat->nixos_count > 0) {
            ui_strcat(c->title, sizeof(c->title), " (");
            ui_strcat_u32(c->title, sizeof(c->title), cat->nixos_count);
            ui_strcat(c->title, sizeof(c->title), ")");
        }
        c->subtitle[0] = '\0';
        c->badge[0] = '\0';
        ui->card_rects[n].x = (INT32)(ui->panel_x + dock_idx * (dock_item_w + ui->dock_gap));
        ui->card_rects[n].y = (INT32)ui->dock_y;
        ui->card_rects[n].w = (INT32)dock_item_w;
        ui->card_rects[n].h = (INT32)ui->dock_h;
        dock_idx++;
        n++;

        /* Dock 1: U-Boot Menu (hidden in nested mode) */
        if (!ui->nested_mode) {
            c = &ui->cards[n];
            c->action = SHENG_CARD_UBOOT_MENU;
            c->style = SHENG_CARD_STYLE_DOCK;
            c->icon_id = SHENG_DOCK_ICON_UBOOT;
            c->entry_idx = -1;
            c->is_active_gen = FALSE;
            ui_strcpy(c->title, sizeof(c->title), "U-Boot menu");
            c->subtitle[0] = '\0';
            c->badge[0] = '\0';
            ui->card_rects[n].x = (INT32)(ui->panel_x + dock_idx * (dock_item_w + ui->dock_gap));
            ui->card_rects[n].y = (INT32)ui->dock_y;
            ui->card_rects[n].w = (INT32)dock_item_w;
            ui->card_rects[n].h = (INT32)ui->dock_h;
            dock_idx++;
            n++;
        }

        /* Dock Last: Reboot */
        c = &ui->cards[n];
        c->action = SHENG_CARD_REBOOT;
        c->style = SHENG_CARD_STYLE_DOCK;
        c->icon_id = SHENG_DOCK_ICON_REBOOT;
        c->entry_idx = -1;
        c->is_active_gen = FALSE;
        ui_strcpy(c->title, sizeof(c->title), "Reboot");
        c->subtitle[0] = '\0';
        c->badge[0] = '\0';
        ui->card_rects[n].x = (INT32)(ui->panel_x + dock_idx * (dock_item_w + ui->dock_gap));
        ui->card_rects[n].y = (INT32)ui->dock_y;
        ui->card_rects[n].w = (INT32)dock_item_w;
        ui->card_rects[n].h = (INT32)ui->dock_h;
        n++;
    } else {
        /* Generations Subpage */
        UINT32 total = cat->nixos_count;
        UINT32 start;
        SHENG_UI_CARD *c;

        if (ui->gen_page >= ui->gen_total_pages) {
            ui->gen_page = 0;
        }
        start = ui->gen_page * SHENG_UI_GEN_PER_PAGE;

        /* 跨页翻动时固定翻页按钮位置，最后一页允许留空。 */
        UINT32 rows = total < SHENG_UI_GEN_PER_PAGE ? total : SHENG_UI_GEN_PER_PAGE;
        UINT32 gap = ui->compact_mode ? 20U : 48U;
        UINT32 list_h = rows * ui->gen_row_h + (rows ? rows - 1U : 0U) * ui->gen_row_gap;
        UINT32 pager_h = ui->gen_total_pages > 1U ? gap + ui->gen_pager_h : 0U;
        UINT32 page_h = ui->header_h + gap + list_h + pager_h + gap + ui->footer_h;
        ui->gen_header_y = ui->screen_h > page_h ? (ui->screen_h - page_h) / 2U : 0U;
        ui->gen_list_y = ui->gen_header_y + ui->header_h + gap;
        ui->gen_pager_y = ui->gen_list_y + list_h + gap;
        ui->gen_footer_y = ui->gen_pager_y + pager_h;

        for (i = 0; i < SHENG_UI_GEN_PER_PAGE && (start + i) < total; i++) {
            const SHENG_BLS_ENTRY *e = &cat->nixos_entries[start + i];
            c = &ui->cards[n];
            c->action = SHENG_CARD_BOOT_NIXOS_ENTRY;
            c->style = SHENG_CARD_STYLE_GEN_ROW;
            c->icon_id = SHENG_DOCK_ICON_NONE;
            c->entry_idx = (INT32)(start + i);
            c->is_active_gen = e->is_default;
            ui_strcpy(c->title, sizeof(c->title), e->title);
            if (e->version[0] != '\0') {
                ui_strcpy(c->subtitle, sizeof(c->subtitle), "Version ");
                ui_strcat(c->subtitle, sizeof(c->subtitle), e->version);
                ui_strcat(c->subtitle, sizeof(c->subtitle), "  \xC2\xB7  ");
                ui_strcat(c->subtitle, sizeof(c->subtitle), e->filename);
            } else {
                ui_strcpy(c->subtitle, sizeof(c->subtitle), e->filename);
            }
            ui->card_rects[n].x = (INT32)ui->panel_x;
            ui->card_rects[n].y = (INT32)(ui->gen_list_y + i * (ui->gen_row_h + ui->gen_row_gap));
            ui->card_rects[n].w = (INT32)ui->panel_w;
            ui->card_rects[n].h = (INT32)ui->gen_row_h;
            n++;
        }

        if (ui->gen_total_pages > 1U) {
            UINT32 next_page = (ui->gen_page + 1U) % ui->gen_total_pages;
            c = &ui->cards[n];
            c->action = SHENG_CARD_NEXT_GEN_PAGE;
            c->style = SHENG_CARD_STYLE_GEN_PAGER;
            c->icon_id = SHENG_DOCK_ICON_NONE;
            c->entry_idx = -1;
            c->is_active_gen = FALSE;
            ui_strcpy(c->title, sizeof(c->title), "Next page (");
            ui_strcat_u32(c->title, sizeof(c->title), next_page + 1U);
            ui_strcat(c->title, sizeof(c->title), " / ");
            ui_strcat_u32(c->title, sizeof(c->title), ui->gen_total_pages);
            ui_strcat(c->title, sizeof(c->title), ")");
            c->subtitle[0] = '\0';
            c->badge[0] = '\0';
            ui->card_rects[n].x = (INT32)(ui->panel_x + (ui->panel_w - ui->gen_pager_w) / 2U);
            ui->card_rects[n].y = (INT32)ui->gen_pager_y;
            ui->card_rects[n].w = (INT32)ui->gen_pager_w;
            ui->card_rects[n].h = (INT32)ui->gen_pager_h;
            n++;
        }

        /* Explicit Back capsule (interactive via both touch & 3 buttons). */
        c = &ui->cards[n];
        c->action = SHENG_CARD_BACK_TO_MAIN;
        c->style = SHENG_CARD_STYLE_BACK_PILL;
        c->icon_id = SHENG_DOCK_ICON_BACK;
        c->entry_idx = -1;
        c->is_active_gen = FALSE;
        ui_strcpy(c->title, sizeof(c->title), "Back");
        c->subtitle[0] = '\0';
        c->badge[0] = '\0';
        ui->card_rects[n].x = (INT32)(ui->panel_x + ui->panel_w - ui->back_pill_w);
        ui->card_rects[n].y = (INT32)(ui->gen_header_y + (ui->header_h - ui->back_pill_h) / 2U);
        ui->card_rects[n].w = (INT32)ui->back_pill_w;
        ui->card_rects[n].h = (INT32)ui->back_pill_h;
        n++;
    }

    ui->card_count = n;
    if (ui->selected >= ui->card_count && ui->card_count > 0) {
        ui->selected = ui->card_count - 1U;
    }
}

/* 文字在指定区域按大写字高居中，最长以实际像素宽度截断。 */
static VOID label(SHENG_SURFACE *s, INT32 x, INT32 y, INT32 w, INT32 h,
                  const char *text, SHENG_FONT_ID font, SHENG_COLOR color)
{
    if (w > 0) {
        sheng_surf_draw_inter(s, x, sheng_font_cap_y(font, y, h), text, font, 0, color, w);
    }
}

static VOID icon_mask(SHENG_SURFACE *s, INT32 x, INT32 y, UINT32 size,
                      const UINT8 *mask, UINT32 source_size, SHENG_COLOR color)
{
    sheng_surf_alpha_mask_scaled(s, x, y, size, size, mask, source_size, source_size, color, 255U);
}

static VOID solid(SHENG_SURFACE *s, INT32 x, INT32 y, INT32 w, INT32 h,
                  INT32 radius, SHENG_COLOR fill)
{
    sheng_surf_round_rect(s, x, y, w, h, radius, 0, fill, fill);
}

VOID sheng_ui_draw_pill(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    char text[48] = "Booting in ";
    SHENG_SURFACE *s;
    INT32 w, h, inset, track_h, track_w, track_y, text_w;
    if (!gfx || !ui || ui->view != SHENG_VIEW_MAIN ||
        !sheng_gfx_begin_region(gfx, ui->pill_w, ui->pill_h, MD_SURFACE)) {
        return;
    }
    s = &gfx->surface;
    w = (INT32)ui->pill_w;
    h = (INT32)ui->pill_h;
    inset = ui->compact_mode ? 30 : 64;
    track_h = ui->compact_mode ? 4 : 8;
    track_w = w - 2 * inset;
    track_y = h - (ui->compact_mode ? 13 : 24);

    solid(s, 0, 0, w, h, (INT32)ui->pill_radius, MD_CONTAINER_HIGH);
    if (ui->countdown_active) {
        ui_strcat_u32(text, sizeof(text), ui->countdown_secs);
        ui_strcat(text, sizeof(text), "s");
        solid(s, inset, track_y, track_w, track_h, track_h / 2, MD_OUTLINE);
        if (ui->countdown_secs && ui->countdown_total_secs) {
            UINT32 secs = ui->countdown_secs > ui->countdown_total_secs
                        ? ui->countdown_total_secs : ui->countdown_secs;
            INT32 fill_w = (INT32)((UINT64)(UINT32)track_w * secs / ui->countdown_total_secs);
            solid(s, inset, track_y, fill_w < track_h ? track_h : fill_w,
                  track_h, track_h / 2, MD_PRIMARY);
        }
    } else {
        ui_strcpy(text, sizeof(text), "Auto-boot paused");
    }
    text_w = (INT32)sheng_font_measure(ui->font_body, text, 0);
    label(s, (w - text_w) / 2, 0, text_w + 2, ui->countdown_active ? track_y : h,
          text, ui->font_body, MD_ON_SURFACE);
    sheng_gfx_commit_region(gfx, ui->pill_x, ui->pill_y);
}

static VOID draw_header(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    BOOLEAN main = ui->view == SHENG_VIEW_MAIN;
    char context[64] = "Xiaomi Pad 6S Pro 12.4";
    INT32 head_h = (INT32)ui->header_h;
    INT32 context_h = ui->compact_mode ? 30 : 58;
    INT32 width = (INT32)ui->panel_w - (INT32)(main ? ui->pill_w : ui->back_pill_w) - 12;
    if (!sheng_gfx_begin_region(gfx, ui->panel_w, ui->header_h, MD_SURFACE)) {
        return;
    }
    if (!main) {
        ui_strcpy(context, sizeof(context), "NixOS  \xC2\xB7  ");
        if (ui->gen_total_pages > 1U) {
            ui_strcat(context, sizeof(context), "Page ");
            ui_strcat_u32(context, sizeof(context), ui->gen_page + 1U);
            ui_strcat(context, sizeof(context), " of ");
            ui_strcat_u32(context, sizeof(context), ui->gen_total_pages);
        } else {
            ui_strcat_u32(context, sizeof(context), ui->gen_total_count);
            ui_strcat(context, sizeof(context), ui->gen_total_count == 1U ? " entry" : " entries");
        }
    }
    label(&gfx->surface, 0, 0, width, context_h, context, ui->font_caption, MD_PRIMARY);
    label(&gfx->surface, 0, context_h, width, head_h - context_h,
          main ? "Choose a system" : "Generations", ui->font_display, MD_ON_SURFACE);
    sheng_gfx_commit_region(gfx, ui->panel_x, main ? ui->header_y : ui->gen_header_y);
    if (main) {
        sheng_ui_draw_pill(gfx, ui);
    }
}

/* 焦点环与按压缩进留在卡片热区内，单次重绘即可擦除旧状态。 */
static VOID card_surface(SHENG_SURFACE *s, const SHENG_UI_STATE *ui, UINT32 idx,
                         INT32 radius, SHENG_COLOR idle)
{
    INT32 w = (INT32)s->width;
    INT32 h = (INT32)s->height;
    INT32 ring = (INT32)ui->border_sel_w;
    INT32 inset = 0;
    SHENG_COLOR fill = idle;
    if (idx == ui->selected) {
        fill = ui->pressed ? MD_PRESSED : MD_PRIMARY;
        if (ui->keyboard_focus) {
            sheng_surf_round_rect(s, 0, 0, w, h, radius, ring, MD_SURFACE, MD_PRIMARY);
            inset = ring * 2;
        } else if (ui->pressed) {
            inset = ring;
        }
    }
    solid(s, inset, inset, w - 2 * inset, h - 2 * inset, radius - inset, fill);
}

static VOID draw_hero(SHENG_SURFACE *s, const SHENG_UI_STATE *ui, UINT32 idx)
{
    const SHENG_UI_CARD *card = &ui->cards[idx];
    BOOLEAN selected = idx == ui->selected;
    BOOLEAN nix = card->style == SHENG_CARD_STYLE_HERO_NIXOS;
    INT32 w = (INT32)s->width;
    INT32 h = (INT32)s->height;
    INT32 pad = ui->compact_mode ? 30 : 76;
    INT32 emblem = (INT32)ui->logo_size;
    INT32 badge_h = ui->compact_mode ? 34 : 64;
    INT32 badge_pad = ui->compact_mode ? 13 : 24;
    INT32 badge_w = (INT32)sheng_font_measure(ui->font_caption, card->badge, 0) + 2 * badge_pad;
    INT32 badge_x = w - pad - badge_w;
    INT32 arrow = ui->compact_mode ? 42 : 96;
    INT32 arrow_x = w - pad - arrow;
    INT32 arrow_y = h - pad - arrow;
    INT32 title_h = ui->compact_mode ? 56 : 142;
    INT32 subtitle_h = ui->compact_mode ? 32 : 60;
    INT32 subtitle_y = h - pad - subtitle_h;
    INT32 text_w = arrow_x - 2 * pad;
    SHENG_COLOR fg = selected ? MD_ON_PRIMARY : MD_ON_SURFACE;
    SHENG_COLOR secondary = selected ? MD_PRIMARY_CONTAINER : MD_ON_VARIANT;
    SHENG_COLOR accent = selected ? MD_ON_PRIMARY : (nix ? MD_PRIMARY : MD_TERTIARY);
    SHENG_COLOR tag = selected ? MD_ON_PRIMARY : MD_CONTAINER_HIGH;

    card_surface(s, ui, idx, (INT32)ui->hero_radius, MD_CONTAINER);
    icon_mask(s, pad, pad, emblem, nix ? SHENG_ICON_PACKAGE : SHENG_ICON_TABLET,
              SHENG_LOGO_SIZE, accent);
    if (badge_x > pad + emblem) {
        solid(s, badge_x, pad, badge_w, badge_h, badge_h / 2, tag);
        label(s, badge_x + badge_pad, pad, badge_w - badge_pad, badge_h, card->badge,
              ui->font_caption, selected ? MD_ON_PRIMARY_CONTAINER : MD_ON_SURFACE);
    }
    label(s, pad, subtitle_y - title_h, text_w, title_h, card->title, ui->font_display, fg);
    label(s, pad, subtitle_y, text_w, subtitle_h, card->subtitle, ui->font_body, secondary);

    solid(s, arrow_x, arrow_y, arrow, arrow, arrow / 2, tag);
    icon_mask(s, arrow_x + arrow / 4, arrow_y + arrow / 4, arrow / 2,
              SHENG_ICON_FORWARD, SHENG_DOCK_ICON_SIZE,
              selected ? MD_ON_PRIMARY_CONTAINER : MD_ON_SURFACE);
}

static VOID draw_button(SHENG_SURFACE *s, const SHENG_UI_STATE *ui, UINT32 idx)
{
    const SHENG_UI_CARD *card = &ui->cards[idx];
    const UINT8 *icon = lookup_dock_icon(card->icon_id);
    INT32 w = (INT32)s->width;
    INT32 h = (INT32)s->height;
    INT32 size = (INT32)ui->dock_icon_size;
    INT32 gap = ui->compact_mode ? 12 : 22;
    INT32 content = (INT32)sheng_font_measure(ui->font_body, card->title, 0);
    SHENG_COLOR fg = idx == ui->selected ? MD_ON_PRIMARY : MD_ON_SURFACE;
    if (icon) {
        content += size + gap;
    }
    INT32 x = (w - content) / 2;
    if (x < 12) {
        x = 12;
    }
    card_surface(s, ui, idx, h / 2, MD_CONTAINER_HIGH);
    if (icon) {
        icon_mask(s, x, (h - size) / 2, size, icon, SHENG_DOCK_ICON_SIZE,
                  idx == ui->selected ? MD_ON_PRIMARY : MD_PRIMARY);
        x += size + gap;
    }
    label(s, x, 0, w - x - 8, h, card->title, ui->font_body, fg);
}

static VOID draw_row(SHENG_SURFACE *s, const SHENG_UI_STATE *ui, UINT32 idx)
{
    const SHENG_UI_CARD *card = &ui->cards[idx];
    BOOLEAN sel = idx == ui->selected;
    INT32 w = (INT32)s->width;
    INT32 h = (INT32)s->height;
    INT32 pad = ui->compact_mode ? 26 : 54;
    INT32 arrow = (INT32)ui->dock_icon_size;
    INT32 right = w - pad - arrow;
    INT32 line_h = ui->compact_mode ? 36 : 74;
    INT32 sub_h = ui->compact_mode ? 24 : 48;
    INT32 top = (h - line_h - sub_h) / 2;
    SHENG_COLOR fg = sel ? MD_ON_PRIMARY : MD_ON_SURFACE;

    card_surface(s, ui, idx, (INT32)ui->gen_row_radius, MD_CONTAINER);
    icon_mask(s, right, (h - arrow) / 2, arrow, SHENG_ICON_FORWARD, SHENG_DOCK_ICON_SIZE,
              sel ? MD_ON_PRIMARY : MD_ON_VARIANT);
    if (card->is_active_gen) {
        INT32 bh = ui->compact_mode ? 32 : 60;
        INT32 bp = ui->compact_mode ? 12 : 24;
        INT32 bw = (INT32)sheng_font_measure(ui->font_caption, "Default", 0) + 2 * bp;
        right -= bw + pad;
        solid(s, right, (h - bh) / 2, bw, bh, bh / 2, MD_SECONDARY);
        label(s, right + bp, (h - bh) / 2, bw - bp, bh, "Default",
              ui->font_caption, MD_ON_SECONDARY);
    }
    label(s, pad, top, right - 2 * pad, line_h, card->title, ui->font_title, fg);
    label(s, pad, top + line_h, right - 2 * pad, sub_h, card->subtitle, ui->font_caption,
          sel ? MD_PRIMARY_CONTAINER : MD_ON_VARIANT);
}

VOID sheng_ui_draw_card(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx)
{
    const SHENG_RECT *r;
    if (!gfx || !ui || idx >= ui->card_count) {
        return;
    }
    r = &ui->card_rects[idx];
    if (!sheng_gfx_begin_region(gfx, (UINT32)r->w, (UINT32)r->h, MD_SURFACE)) {
        return;
    }
    switch (ui->cards[idx].style) {
    case SHENG_CARD_STYLE_HERO_NIXOS:
    case SHENG_CARD_STYLE_HERO_ANDROID:
        draw_hero(&gfx->surface, ui, idx);
        break;
    case SHENG_CARD_STYLE_GEN_ROW:
        draw_row(&gfx->surface, ui, idx);
        break;
    default:
        draw_button(&gfx->surface, ui, idx);
        break;
    }
    sheng_gfx_commit_region(gfx, (UINT32)r->x, (UINT32)r->y);
}

static INT32 draw_key_hint(SHENG_SURFACE *s, const SHENG_UI_STATE *ui, INT32 x,
                           const char *key, const char *action)
{
    INT32 h = ui->compact_mode ? 32 : 60;
    INT32 y = ((INT32)s->height - h) / 2;
    INT32 gap = ui->compact_mode ? 12 : 20;
    INT32 key_w = (INT32)sheng_font_measure(ui->font_caption, key, 0) + gap * 2;
    sheng_surf_round_rect(s, x, y, key_w, h, h / 4, ui->compact_mode ? 1 : 2,
                          MD_SURFACE, MD_OUTLINE);
    label(s, x + gap, y, key_w - gap, h, key, ui->font_caption, MD_ON_SURFACE);
    x += key_w + gap;
    label(s, x, y, (INT32)s->width - x, h, action, ui->font_caption, MD_ON_VARIANT);
    return x + (INT32)sheng_font_measure(ui->font_caption, action, 0) + gap * 3;
}

VOID sheng_ui_draw_footer(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    if (!gfx || !ui ||
        !sheng_gfx_begin_region(gfx, ui->panel_w, ui->footer_h, MD_SURFACE)) {
        return;
    }
    SHENG_SURFACE *s = &gfx->surface;
    INT32 w = (INT32)s->width;
    INT32 h = (INT32)s->height;
    if (ui->status_msg[0]) {
        solid(s, 0, 0, w, h, h / 3, ui->status_is_error ? MD_ERROR_CONTAINER : MD_CONTAINER_HIGH);
        label(s, h / 2, 0, w - h, h, ui->status_msg, ui->font_caption,
              ui->status_is_error ? MD_ON_ERROR_CONTAINER : MD_ON_SURFACE);
    } else {
        INT32 x = draw_key_hint(s, ui, 0, "Volume +/-", "Navigate");
        x = draw_key_hint(s, ui, x, "Power", "Confirm");
        const char *hint = "Tap to open";
        INT32 hint_w = (INT32)sheng_font_measure(ui->font_caption, hint, 0);
        if (ui->touch_available && w - hint_w >= x) {
            label(s, w - hint_w, 0, hint_w, h, hint, ui->font_caption, MD_ON_VARIANT);
        }
    }
    sheng_gfx_commit_region(gfx, ui->panel_x, ui->view == SHENG_VIEW_MAIN ? ui->footer_y : ui->gen_footer_y);
}

VOID sheng_ui_draw_full(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    if (!gfx || !ui) {
        return;
    }
    sheng_gfx_fill_screen(gfx, MD_SURFACE);
    draw_header(gfx, ui);
    for (UINT32 i = 0; i < ui->card_count; i++) {
        sheng_ui_draw_card(gfx, ui, i);
    }
    sheng_ui_draw_footer(gfx, ui);
}
