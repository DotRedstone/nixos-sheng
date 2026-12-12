/*
 * Obsidian Glass Boot UI layout builder and local dirty-region GOP Blt renderer.
 * Dual-OS side-by-side Hero cards (NixOS & Android) + floating Utility Dock +
 * cohesive Generations subpage with baked anti-aliased Inter & 4x vector icons.
 */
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
    UINT32 gen_total_h;

    if (!ui) {
        return;
    }

    if (screen_h >= 1800U && screen_w >= 2200U) {
        /* Flagship native 3048x2032 landscape tablet profile */
        ui->compact_mode = FALSE;
        ui->font_display = SHENG_FONT_DISPLAY;  /* 58px Inter Display SemiBold */
        ui->font_title   = SHENG_FONT_TITLE;    /* 38px Inter SemiBold */
        ui->font_body    = SHENG_FONT_BODY;     /* 26px Inter Medium */
        ui->font_caption = SHENG_FONT_CAPTION;  /* 21px Inter Medium */

        ui->panel_w = (screen_w >= 2200U) ? 1920U : (screen_w - 160U);
        ui->header_h = 124U;
        header_gap = 72U;

        ui->hero_gap = 48U;
        ui->hero_w = (ui->panel_w - ui->hero_gap) / 2U; /* 936px */
        ui->hero_h = 700U;
        ui->hero_radius = 40U;
        ui->logo_size = SHENG_LOGO_SIZE; /* 168px native 1:1 */

        dock_gap_top = 56U;
        ui->dock_h = 108U;
        ui->dock_gap = 28U;
        ui->dock_radius = 30U;
        ui->dock_icon_size = SHENG_DOCK_ICON_SIZE; /* 34px native 1:1 */

        ui->pill_w = 344U;
        ui->pill_h = 84U;
        ui->pill_radius = 26U;

        ui->back_pill_w = 188U;
        ui->back_pill_h = 78U;
        ui->gen_row_h = 136U;
        ui->gen_row_gap = 20U;
        ui->gen_row_radius = 28U;
        ui->gen_pager_w = 420U;
        ui->gen_pager_h = 84U;

        footer_gap = 64U;
        ui->footer_h = 68U;
        ui->border_sel_w = 3U;
        ui->border_norm_w = 2U;
    } else {
        /* Compact <1800px display profile */
        UINT32 margin_x = (screen_w > 960U) ? 80U : 32U;
        ui->compact_mode = TRUE;
        ui->font_display = SHENG_FONT_TITLE;    /* 38px */
        ui->font_title   = SHENG_FONT_BODY;     /* 26px */
        ui->font_body    = SHENG_FONT_CAPTION;  /* 21px */
        ui->font_caption = SHENG_FONT_MICRO;    /* 16px */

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
        ui->dock_radius = 20U;
        ui->dock_icon_size = 24U;

        ui->pill_w = 248U;
        ui->pill_h = 58U;
        ui->pill_radius = 18U;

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
        ui->border_norm_w = 1U;
    }

    ui->panel_x = (screen_w > ui->panel_w) ? ((screen_w - ui->panel_w) / 2U) : 0U;

    /* Center main Dual-OS Hero + Utility Dock composition vertically. */
    main_total_h = ui->header_h + header_gap + ui->hero_h + dock_gap_top + ui->dock_h + footer_gap + ui->footer_h;
    ui->header_y = (screen_h > main_total_h) ? ((screen_h - main_total_h) / 2U) : 20U;
    ui->hero_y = ui->header_y + ui->header_h + header_gap;
    ui->dock_y = ui->hero_y + ui->hero_h + dock_gap_top;
    ui->footer_y = ui->dock_y + ui->dock_h + footer_gap;

    ui->pill_x = ui->panel_x + ui->panel_w - ui->pill_w;
    ui->pill_y = ui->header_y + (ui->header_h > ui->pill_h ? (ui->header_h - ui->pill_h) / 2U : 0U);

    /* Center Generations Subpage vertically within the exact same panel column. */
    {
        UINT32 gen_hdr_gap = ui->compact_mode ? 28U : 52U;
        UINT32 gen_bot_gap = ui->compact_mode ? 20U : 36U;
        gen_total_h = ui->header_h + gen_hdr_gap +
                      SHENG_UI_GEN_PER_PAGE * ui->gen_row_h +
                      (SHENG_UI_GEN_PER_PAGE - 1U) * ui->gen_row_gap +
                      gen_bot_gap + ui->gen_pager_h +
                      gen_bot_gap + ui->footer_h;
        ui->gen_header_y = (screen_h > gen_total_h) ? ((screen_h - gen_total_h) / 2U) : 20U;
        ui->gen_list_y = ui->gen_header_y + ui->header_h + gen_hdr_gap;
        ui->gen_pager_y = ui->gen_list_y +
                          SHENG_UI_GEN_PER_PAGE * ui->gen_row_h +
                          (SHENG_UI_GEN_PER_PAGE - 1U) * ui->gen_row_gap +
                          gen_bot_gap;
    }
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
        UINT32 dock_total_w;
        UINT32 dock_start_x;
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
            ui_strcpy(c->subtitle, sizeof(c->subtitle), "Default systemd-boot Entry");
        }
        ui_strcpy(c->badge, sizeof(c->badge), "DEFAULT");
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
            ui_strcpy(c->subtitle, sizeof(c->subtitle), "Slot A \xC2\xB7 Next Reboot");
        } else {
            ui_strcpy(c->subtitle, sizeof(c->subtitle), "Slot A \xC2\xB7 Direct Boot");
        }
        ui_strcpy(c->badge, sizeof(c->badge), "SLOT A");
        ui->card_rects[n].x = (INT32)(ui->panel_x + ui->hero_w + ui->hero_gap);
        ui->card_rects[n].y = (INT32)ui->hero_y;
        ui->card_rects[n].w = (INT32)ui->hero_w;
        ui->card_rects[n].h = (INT32)ui->hero_h;
        n++;

        /* Floating Utility Dock: 3 pills (normal) or 2 pills (nested), centered symmetrically. */
        if (ui->compact_mode) {
            dock_item_w = (dock_count == 3U) ? 310U : 340U;
        } else {
            dock_item_w = (dock_count == 3U) ? 496U : 536U;
        }
        if (dock_count * dock_item_w + (dock_count - 1U) * ui->dock_gap > ui->panel_w) {
            dock_item_w = (ui->panel_w - (dock_count - 1U) * ui->dock_gap) / dock_count;
        }
        dock_total_w = dock_count * dock_item_w + (dock_count - 1U) * ui->dock_gap;
        dock_start_x = ui->panel_x + (ui->panel_w - dock_total_w) / 2U;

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
        ui->card_rects[n].x = (INT32)(dock_start_x + dock_idx * (dock_item_w + ui->dock_gap));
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
            ui_strcpy(c->title, sizeof(c->title), "U-Boot Menu");
            c->subtitle[0] = '\0';
            c->badge[0] = '\0';
            ui->card_rects[n].x = (INT32)(dock_start_x + dock_idx * (dock_item_w + ui->dock_gap));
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
        ui->card_rects[n].x = (INT32)(dock_start_x + dock_idx * (dock_item_w + ui->dock_gap));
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
            if (e->has_gen_num) {
                ui_strcpy(c->badge, sizeof(c->badge), "GEN ");
                ui_strcat_u32(c->badge, sizeof(c->badge), (UINT32)e->gen_num);
            } else {
                ui_strcpy(c->badge, sizeof(c->badge), "BASE");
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
            ui_strcpy(c->title, sizeof(c->title), "Next Page (");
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

        /* Explicit top-left Back capsule (interactive via both touch & 3 buttons). */
        c = &ui->cards[n];
        c->action = SHENG_CARD_BACK_TO_MAIN;
        c->style = SHENG_CARD_STYLE_BACK_PILL;
        c->icon_id = SHENG_DOCK_ICON_BACK;
        c->entry_idx = -1;
        c->is_active_gen = FALSE;
        ui_strcpy(c->title, sizeof(c->title), "Back");
        c->subtitle[0] = '\0';
        c->badge[0] = '\0';
        ui->card_rects[n].x = (INT32)ui->panel_x;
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

/* [Top Countdown / Count Pill] */
static VOID paint_pill_into_surface(
    SHENG_SURFACE *s,
    const SHENG_UI_STATE *ui,
    INT32 ox,
    INT32 oy)
{
    char label[48];
    SHENG_COLOR border_col;
    SHENG_COLOR dot_col;
    SHENG_COLOR text_col;
    INT32 dot_r = ui->compact_mode ? 4 : 6;
    INT32 dot_cx;
    INT32 dot_cy;
    INT32 bar_inset = ui->compact_mode ? 18 : 26;
    INT32 bar_h = ui->compact_mode ? 4 : 5;
    INT32 bar_w = (INT32)ui->pill_w - 2 * bar_inset;
    INT32 bar_y = oy + (INT32)ui->pill_h - (ui->compact_mode ? 12 : 16);
    UINT32 text_w;
    INT32 content_w;
    INT32 start_x;
    INT32 text_y;

    if (ui->view == SHENG_VIEW_GENERATIONS) {
        if (ui->gen_total_pages > 1U) {
            ui_strcpy(label, sizeof(label), "Page ");
            ui_strcat_u32(label, sizeof(label), ui->gen_page + 1U);
            ui_strcat(label, sizeof(label), " / ");
            ui_strcat_u32(label, sizeof(label), ui->gen_total_pages);
        } else {
            ui_strcat_u32((label[0] = '\0', label), sizeof(label), ui->gen_total_count);
            ui_strcat(label, sizeof(label), ui->gen_total_count == 1U ? " generation" : " generations");
        }
        border_col = SHENG_COL_PILL_BORDER;
        dot_col = SHENG_COL_NIX_BORDER;
        text_col = SHENG_COL_TEXT_NORMAL;
    } else if (ui->countdown_active) {
        ui_strcpy(label, sizeof(label), "Booting in ");
        ui_strcat_u32(label, sizeof(label), ui->countdown_secs);
        ui_strcat(label, sizeof(label), "s");
        border_col = SHENG_COL_PILL_BORDER_ACT;
        dot_col = SHENG_COL_NIX_BORDER;
        text_col = SHENG_COL_TEXT_BRIGHT;
    } else {
        ui_strcpy(label, sizeof(label), "Paused");
        border_col = SHENG_COL_PILL_BORDER;
        dot_col = SHENG_COL_EYEBROW;
        text_col = SHENG_COL_TEXT_MUTED;
    }

    sheng_surf_round_rect(
        s,
        ox,
        oy,
        (INT32)ui->pill_w,
        (INT32)ui->pill_h,
        (INT32)ui->pill_radius,
        (INT32)ui->border_norm_w,
        SHENG_COL_PILL_BG,
        border_col);

    text_w = sheng_font_measure(ui->font_body, label, 0);
    content_w = dot_r * 2 + (ui->compact_mode ? 10 : 14) + (INT32)text_w;
    start_x = ox + ((INT32)ui->pill_w - content_w) / 2;

    if (ui->view == SHENG_VIEW_MAIN) {
        INT32 text_area_h = (INT32)ui->pill_h - (ui->compact_mode ? 16 : 22);
        INT32 pill_text_x = start_x + dot_r * 2 + (ui->compact_mode ? 10 : 14);
        INT32 pill_text_max = ox + (INT32)ui->pill_w - pill_text_x - 16;
        dot_cx = start_x + dot_r;
        dot_cy = oy + text_area_h / 2 + 2;
        text_y = sheng_font_cap_y(ui->font_body, oy + 2, text_area_h);

        sheng_surf_circle(s, dot_cx, dot_cy, dot_r, dot_col);
        if (pill_text_max > 0) {
            sheng_surf_draw_inter(
                s,
                pill_text_x,
                text_y,
                label,
                ui->font_body,
                0,
                text_col,
                pill_text_max);
        }

        /* Subtle bottom progress bar inside countdown pill. */
        if (bar_w > 12) {
            sheng_surf_round_rect(
                s,
                ox + bar_inset,
                bar_y,
                bar_w,
                bar_h,
                bar_h / 2,
                0,
                SHENG_COL_PILL_TRACK,
                SHENG_COL_PILL_TRACK);
            if (ui->countdown_active && ui->countdown_total_secs > 0 && ui->countdown_secs > 0) {
                UINT32 num = (ui->countdown_secs > ui->countdown_total_secs)
                    ? ui->countdown_total_secs : ui->countdown_secs;
                INT32 fill_w = (INT32)(((UINT64)(UINT32)bar_w * (UINT64)num) /
                                       (UINT64)ui->countdown_total_secs);
                if (fill_w < bar_h) {
                    fill_w = bar_h;
                }
                sheng_surf_round_rect(
                    s,
                    ox + bar_inset,
                    bar_y,
                    fill_w,
                    bar_h,
                    bar_h / 2,
                    0,
                    SHENG_COL_NIX_BORDER,
                    SHENG_COL_NIX_BORDER);
            }
        }
    } else {
        INT32 pill_text_x = start_x + dot_r * 2 + (ui->compact_mode ? 10 : 14);
        INT32 pill_text_max = ox + (INT32)ui->pill_w - pill_text_x - 16;
        dot_cx = start_x + dot_r;
        dot_cy = oy + (INT32)ui->pill_h / 2;
        text_y = sheng_font_cap_y(ui->font_body, oy, (INT32)ui->pill_h);
        sheng_surf_circle(s, dot_cx, dot_cy, dot_r, dot_col);
        if (pill_text_max > 0) {
            sheng_surf_draw_inter(
                s,
                pill_text_x,
                text_y,
                label,
                ui->font_body,
                0,
                text_col,
                pill_text_max);
        }
    }
}

/* [Minimal Flagship Top Bar] */
static VOID draw_header(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    UINT32 hdr_y = (ui->view == SHENG_VIEW_MAIN) ? ui->header_y : ui->gen_header_y;
    const char *eyebrow = "XIAOMI PAD 6S PRO";
    const char *heading = (ui->view == SHENG_VIEW_MAIN) ? "Sheng Boot" : "NixOS Generations";
    INT32 left_x = (ui->view == SHENG_VIEW_MAIN) ? 4 : (INT32)(ui->back_pill_w + (ui->compact_mode ? 24U : 36U));
    INT32 eyebrow_y = ui->compact_mode ? 8 : 12;
    INT32 heading_y = ui->compact_mode ? 34 : 48;
    INT32 max_left_w = (INT32)(ui->panel_w - ui->pill_w) - left_x - 24;
    INT32 eyebrow_track = ui->compact_mode ? 2 : 4;

    if (!sheng_gfx_begin_region(gfx, ui->panel_w, ui->header_h, SHENG_COL_BG)) {
        return;
    }

    if (max_left_w > 0) {
        sheng_surf_draw_inter(&gfx->surface, left_x, eyebrow_y, eyebrow, ui->font_caption,
                              eyebrow_track, SHENG_COL_EYEBROW, max_left_w);
        sheng_surf_draw_inter(&gfx->surface, left_x, heading_y, heading, ui->font_display,
                              0, SHENG_COL_HEADING, max_left_w);
    }

    paint_pill_into_surface(
        &gfx->surface,
        ui,
        (INT32)(ui->pill_x - ui->panel_x),
        (INT32)(ui->header_h > ui->pill_h ? (ui->header_h - ui->pill_h) / 2U : 0U));

    sheng_gfx_commit_region(gfx, ui->panel_x, hdr_y);
}

VOID sheng_ui_draw_pill(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    UINT32 py;
    if (!gfx || !ui) {
        return;
    }
    py = (ui->view == SHENG_VIEW_MAIN)
        ? ui->pill_y
        : (ui->gen_header_y + (ui->header_h > ui->pill_h ? (ui->header_h - ui->pill_h) / 2U : 0U));

    if (!sheng_gfx_begin_region(gfx, ui->pill_w, ui->pill_h, SHENG_COL_BG)) {
        return;
    }
    paint_pill_into_surface(&gfx->surface, ui, 0, 0);
    sheng_gfx_commit_region(gfx, ui->pill_x, py);
}

/* [Hero Card Renderer (Side-by-Side NixOS & Android)] */
static VOID draw_hero_card(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx)
{
    const SHENG_UI_CARD *card = &ui->cards[idx];
    BOOLEAN sel = (idx == ui->selected) ? TRUE : FALSE;
    BOOLEAN is_nix = (card->style == SHENG_CARD_STYLE_HERO_NIXOS) ? TRUE : FALSE;
    UINT32 w = ui->hero_w;
    UINT32 h = ui->hero_h;
    SHENG_COLOR top_c;
    SHENG_COLOR bot_c;
    SHENG_COLOR border_c;
    SHENG_COLOR sheen_c;
    SHENG_COLOR glow_c;
    SHENG_COLOR title_c;
    SHENG_COLOR sub_c;
    SHENG_COLOR tag_bg;
    SHENG_COLOR tag_bd;
    SHENG_COLOR tag_fg;
    UINT8 sheen_a;
    UINT8 glow_a;
    UINT8 logo_op;
    INT32 bw;
    INT32 cx = (INT32)(w / 2U);
    INT32 logo_y;
    INT32 glow_r;
    INT32 title_y;
    INT32 sub_y;
    INT32 tag_y;
    INT32 tag_h;
    INT32 tag_w;
    INT32 tag_track = ui->compact_mode ? 2 : 3;
    UINT32 tw;

    if (!sheng_gfx_begin_region(gfx, w, h, SHENG_COL_BG)) {
        return;
    }

    if (sel) {
        if (is_nix) {
            top_c = SHENG_COL_NIX_TOP;
            bot_c = SHENG_COL_NIX_BOT;
            border_c = SHENG_COL_NIX_BORDER;
            sheen_c = SHENG_COL_NIX_SHEEN;
            glow_c = SHENG_COL_NIX_GLOW;
            sub_c = SHENG_COL_NIX_SUB_SEL;
            tag_bg = SHENG_COL_NIX_TAG_BG;
            tag_bd = SHENG_COL_NIX_TAG_BORDER;
            tag_fg = SHENG_COL_NIX_BORDER;
        } else {
            top_c = SHENG_COL_AND_TOP;
            bot_c = SHENG_COL_AND_BOT;
            border_c = SHENG_COL_AND_BORDER;
            sheen_c = SHENG_COL_AND_SHEEN;
            glow_c = SHENG_COL_AND_GLOW;
            sub_c = SHENG_COL_AND_SUB_SEL;
            tag_bg = SHENG_COL_AND_TAG_BG;
            tag_bd = SHENG_COL_AND_TAG_BORDER;
            tag_fg = SHENG_COL_AND_BORDER;
        }
        title_c = SHENG_COL_TEXT_BRIGHT;
        sheen_a = 90U;
        glow_a = 108U;
        logo_op = 255U;
        bw = (INT32)ui->border_sel_w;
    } else {
        top_c = SHENG_COL_HERO_IDLE;
        bot_c = SHENG_COL_HERO_IDLE;
        border_c = SHENG_COL_HERO_IDLE_BORDER;
        sheen_c = SHENG_COL_HERO_IDLE_BORDER;
        glow_c = is_nix ? SHENG_COL_NIX_GLOW : SHENG_COL_AND_GLOW;
        title_c = SHENG_COL_TEXT_NORMAL;
        sub_c = SHENG_COL_EYEBROW;
        tag_bg = SHENG_COL_TAG_IDLE_BG;
        tag_bd = SHENG_COL_TAG_IDLE_BORDER;
        tag_fg = SHENG_COL_TAG_IDLE_TEXT;
        sheen_a = 24U;
        glow_a = 28U;
        logo_op = 215U;
        bw = (INT32)ui->border_norm_w;
    }

    sheng_surf_round_rect_grad(
        &gfx->surface,
        0,
        0,
        (INT32)w,
        (INT32)h,
        (INT32)ui->hero_radius,
        bw,
        top_c,
        bot_c,
        border_c,
        sheen_c,
        sheen_a);

    /* Subtle ambient radial halo centered behind the OS emblem. */
    logo_y = (INT32)(h * 19U / 100U);
    glow_r = (INT32)(ui->logo_size * 115U / 100U);
    sheng_surf_radial_glow(
        &gfx->surface,
        cx,
        logo_y + (INT32)(ui->logo_size / 2U),
        glow_r,
        glow_c,
        glow_a);

    /* 4x supersampled OS logo. */
    if (is_nix) {
        sheng_surf_alpha_mask_scaled(
            &gfx->surface,
            cx - (INT32)(ui->logo_size / 2U),
            logo_y,
            ui->logo_size,
            ui->logo_size,
            SHENG_ICON_NIXOS_DEEP,
            SHENG_LOGO_SIZE,
            SHENG_LOGO_SIZE,
            SHENG_COL_NIX_LOGO_DEEP,
            logo_op);
        sheng_surf_alpha_mask_scaled(
            &gfx->surface,
            cx - (INT32)(ui->logo_size / 2U),
            logo_y,
            ui->logo_size,
            ui->logo_size,
            SHENG_ICON_NIXOS_LIGHT,
            SHENG_LOGO_SIZE,
            SHENG_LOGO_SIZE,
            SHENG_COL_NIX_LOGO_LIGHT,
            logo_op);
    } else {
        sheng_surf_alpha_mask_scaled(
            &gfx->surface,
            cx - (INT32)(ui->logo_size / 2U),
            logo_y,
            ui->logo_size,
            ui->logo_size,
            SHENG_ICON_ANDROID,
            SHENG_LOGO_SIZE,
            SHENG_LOGO_SIZE,
            SHENG_COL_AND_LOGO,
            logo_op);
    }

    /* Display OS Title */
    {
        INT32 max_text_w = (INT32)w - 80;
        title_y = logo_y + (INT32)ui->logo_size + (ui->compact_mode ? 26 : 48);
        if (max_text_w > 0) {
            tw = sheng_font_measure(ui->font_display, card->title, 0);
            if (tw > (UINT32)max_text_w) {
                tw = (UINT32)max_text_w;
            }
            sheng_surf_draw_inter(
                &gfx->surface,
                cx - (INT32)(tw / 2U),
                title_y,
                card->title,
                ui->font_display,
                0,
                title_c,
                max_text_w);
        }

        /* Subtitle */
        sub_y = title_y + (INT32)SHENG_FONT_BANKS[ui->font_display].line_height + (ui->compact_mode ? 8 : 14);
        if (max_text_w > 0) {
            tw = sheng_font_measure(ui->font_body, card->subtitle, 0);
            if (tw > (UINT32)max_text_w) {
                tw = (UINT32)max_text_w;
            }
            sheng_surf_draw_inter(
                &gfx->surface,
                cx - (INT32)(tw / 2U),
                sub_y,
                card->subtitle,
                ui->font_body,
                0,
                sub_c,
                max_text_w);
        }
    }

    /* Bottom refined tag capsule */
    if (card->badge[0] != '\0') {
        UINT32 btw = sheng_font_measure(ui->font_caption, card->badge, tag_track);
        INT32 pad_x = ui->compact_mode ? 18 : 28;
        tag_h = ui->compact_mode ? 38 : 50;
        tag_w = (INT32)btw + 2 * pad_x;
        tag_y = (INT32)h - tag_h - (ui->compact_mode ? 36 : 74);

        sheng_surf_round_rect(
            &gfx->surface,
            cx - tag_w / 2,
            tag_y,
            tag_w,
            tag_h,
            tag_h / 2,
            sel ? 2 : 1,
            tag_bg,
            tag_bd);
        if (tag_w > 12) {
            sheng_surf_draw_inter(
                &gfx->surface,
                cx - (INT32)(btw / 2U),
                sheng_font_cap_y(ui->font_caption, tag_y, tag_h),
                card->badge,
                ui->font_caption,
                tag_track,
                tag_fg,
                tag_w - 12);
        }
    }

    sheng_gfx_commit_region(gfx, (UINT32)ui->card_rects[idx].x, (UINT32)ui->card_rects[idx].y);
}

/* [Utility Dock / Back Pill / Pagination Capsule Renderer] */
static VOID draw_capsule_button(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx)
{
    const SHENG_UI_CARD *card = &ui->cards[idx];
    const SHENG_RECT *r = &ui->card_rects[idx];
    BOOLEAN sel = (idx == ui->selected) ? TRUE : FALSE;
    const UINT8 *icon = lookup_dock_icon(card->icon_id);
    UINT32 w = (UINT32)r->w;
    UINT32 h = (UINT32)r->h;
    INT32 rad = (card->style == SHENG_CARD_STYLE_BACK_PILL)
        ? (INT32)ui->pill_radius
        : (INT32)ui->dock_radius;
    SHENG_COLOR top_c = sel ? SHENG_COL_DOCK_SEL_TOP : SHENG_COL_DOCK_IDLE;
    SHENG_COLOR bot_c = sel ? SHENG_COL_DOCK_SEL_BOT : SHENG_COL_DOCK_IDLE;
    SHENG_COLOR border_c = sel ? SHENG_COL_NIX_BORDER : SHENG_COL_DOCK_IDLE_BORDER;
    SHENG_COLOR sheen_c = sel ? SHENG_COL_NIX_SHEEN : SHENG_COL_DOCK_IDLE_BORDER;
    SHENG_COLOR icon_c = sel ? SHENG_COL_NIX_LOGO_LIGHT : SHENG_COL_DOCK_ICON_IDLE;
    SHENG_COLOR text_c = sel ? SHENG_COL_TEXT_BRIGHT : SHENG_COL_DOCK_TEXT_IDLE;
    UINT32 tw;
    INT32 icon_gap = ui->compact_mode ? 12 : 16;
    INT32 content_w;
    INT32 start_x;
    INT32 text_x;

    if (!sheng_gfx_begin_region(gfx, w, h, SHENG_COL_BG)) {
        return;
    }

    sheng_surf_round_rect_grad(
        &gfx->surface,
        0,
        0,
        (INT32)w,
        (INT32)h,
        rad,
        sel ? (INT32)ui->border_sel_w : (INT32)ui->border_norm_w,
        top_c,
        bot_c,
        border_c,
        sheen_c,
        sel ? 70U : 16U);

    tw = sheng_font_measure(ui->font_body, card->title, 0);
    if (icon) {
        content_w = (INT32)ui->dock_icon_size + icon_gap + (INT32)tw;
        start_x = ((INT32)w - content_w) / 2;
        if (start_x < 16) start_x = 16;
        sheng_surf_alpha_mask_scaled(
            &gfx->surface,
            start_x,
            ((INT32)h - (INT32)ui->dock_icon_size) / 2,
            ui->dock_icon_size,
            ui->dock_icon_size,
            icon,
            SHENG_DOCK_ICON_SIZE,
            SHENG_DOCK_ICON_SIZE,
            icon_c,
            255U);
        text_x = start_x + (INT32)ui->dock_icon_size + icon_gap;
    } else {
        text_x = ((INT32)w - (INT32)tw) / 2;
        if (text_x < 16) text_x = 16;
    }

    {
        INT32 text_max_w = (INT32)w - text_x - 16;
        if (text_max_w > 0) {
            sheng_surf_draw_inter(
                &gfx->surface,
                text_x,
                sheng_font_cap_y(ui->font_body, 0, (INT32)h),
                card->title,
                ui->font_body,
                0,
                text_c,
                text_max_w);
        }
    }

    sheng_gfx_commit_region(gfx, (UINT32)r->x, (UINT32)r->y);
}

/* [Generations Subpage Row Renderer] */
static VOID draw_gen_row_card(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx)
{
    const SHENG_UI_CARD *card = &ui->cards[idx];
    const SHENG_RECT *r = &ui->card_rects[idx];
    BOOLEAN sel = (idx == ui->selected) ? TRUE : FALSE;
    UINT32 w = (UINT32)r->w;
    UINT32 h = (UINT32)r->h;
    SHENG_COLOR top_c = sel ? SHENG_COL_NIX_TOP : SHENG_COL_HERO_IDLE;
    SHENG_COLOR bot_c = sel ? SHENG_COL_NIX_BOT : SHENG_COL_HERO_IDLE;
    SHENG_COLOR border_c = sel ? SHENG_COL_NIX_BORDER : SHENG_COL_HERO_IDLE_BORDER;
    SHENG_COLOR sheen_c = sel ? SHENG_COL_NIX_SHEEN : SHENG_COL_HERO_IDLE_BORDER;
    SHENG_COLOR title_c = sel ? SHENG_COL_TEXT_BRIGHT : SHENG_COL_TEXT_NORMAL;
    SHENG_COLOR sub_c = sel ? SHENG_COL_NIX_SUB_SEL : SHENG_COL_EYEBROW;
    INT32 pad_x = ui->compact_mode ? 24 : 36;
    INT32 tag_w;
    INT32 tag_h = ui->compact_mode ? 34 : 46;
    INT32 text_x;
    INT32 right_bound = (INT32)w - pad_x;
    INT32 title_y;
    INT32 sub_y;
    INT32 total_text_h;

    if (!sheng_gfx_begin_region(gfx, w, h, SHENG_COL_BG)) {
        return;
    }

    sheng_surf_round_rect_grad(
        &gfx->surface,
        0,
        0,
        (INT32)w,
        (INT32)h,
        (INT32)ui->gen_row_radius,
        sel ? (INT32)ui->border_sel_w : (INT32)ui->border_norm_w,
        top_c,
        bot_c,
        border_c,
        sheen_c,
        sel ? 75U : 18U);

    /* Left GEN / BASE pill */
    {
        INT32 track = ui->compact_mode ? 1 : 2;
        UINT32 btw = sheng_font_measure(ui->font_caption, card->badge, track);
        INT32 bpad = ui->compact_mode ? 14 : 20;
        SHENG_COLOR tbg = sel ? SHENG_COL_NIX_TAG_BG : SHENG_COL_TAG_IDLE_BG;
        SHENG_COLOR tbd = sel ? SHENG_COL_NIX_TAG_BORDER : SHENG_COL_TAG_IDLE_BORDER;
        SHENG_COLOR tfg = sel ? SHENG_COL_NIX_BORDER : SHENG_COL_TAG_IDLE_TEXT;

        tag_w = (INT32)btw + 2 * bpad;
        if (tag_w < (ui->compact_mode ? 84 : 116)) {
            tag_w = ui->compact_mode ? 84 : 116;
        }
        sheng_surf_round_rect(
            &gfx->surface,
            pad_x,
            ((INT32)h - tag_h) / 2,
            tag_w,
            tag_h,
            tag_h / 2,
            1,
            tbg,
            tbd);
        sheng_surf_draw_inter(
            &gfx->surface,
            pad_x + (tag_w - (INT32)btw) / 2,
            sheng_font_cap_y(ui->font_caption, ((INT32)h - tag_h) / 2, tag_h),
            card->badge,
            ui->font_caption,
            track,
            tfg,
            tag_w - 8);
    }

    /* Right ACTIVE badge for default generation */
    if (card->is_active_gen) {
        const char *act_label = "ACTIVE";
        INT32 track = ui->compact_mode ? 1 : 2;
        UINT32 atw = sheng_font_measure(ui->font_caption, act_label, track);
        INT32 dot_r = ui->compact_mode ? 4 : 5;
        INT32 apad = ui->compact_mode ? 16 : 22;
        INT32 aw = (INT32)atw + dot_r * 2 + 12 + 2 * apad;
        INT32 ah = tag_h;
        INT32 ax = right_bound - aw;
        INT32 ay = ((INT32)h - ah) / 2;

        sheng_surf_round_rect(
            &gfx->surface,
            ax,
            ay,
            aw,
            ah,
            ah / 2,
            1,
            SHENG_COL_AND_TAG_BG,
            SHENG_COL_AND_TAG_BORDER);
        sheng_surf_circle(
            &gfx->surface,
            ax + apad + dot_r,
            ay + ah / 2,
            dot_r,
            SHENG_COL_AND_BORDER);
        sheng_surf_draw_inter(
            &gfx->surface,
            ax + apad + dot_r * 2 + 12,
            sheng_font_cap_y(ui->font_caption, ay, ah),
            act_label,
            ui->font_caption,
            track,
            SHENG_COL_AND_BORDER,
            aw - 16);
        right_bound = ax - 24;
    }

    /* Middle title + subtitle */
    text_x = pad_x + tag_w + (ui->compact_mode ? 20 : 30);
    total_text_h = (INT32)SHENG_FONT_BANKS[ui->font_title].line_height +
                   (INT32)SHENG_FONT_BANKS[ui->font_caption].line_height +
                   (ui->compact_mode ? 4 : 8);
    title_y = ((INT32)h - total_text_h) / 2;
    sub_y = title_y + (INT32)SHENG_FONT_BANKS[ui->font_title].line_height + (ui->compact_mode ? 4 : 8);

    {
        INT32 text_max_w = right_bound - text_x;
        if (text_max_w > 0) {
            sheng_surf_draw_inter(&gfx->surface, text_x, title_y, card->title,
                                  ui->font_title, 0, title_c, text_max_w);
            sheng_surf_draw_inter(&gfx->surface, text_x, sub_y, card->subtitle,
                                  ui->font_caption, 0, sub_c, text_max_w);
        }
    }

    sheng_gfx_commit_region(gfx, (UINT32)r->x, (UINT32)r->y);
}

VOID sheng_ui_draw_card(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx)
{
    if (!gfx || !ui || idx >= ui->card_count) {
        return;
    }
    switch (ui->cards[idx].style) {
    case SHENG_CARD_STYLE_HERO_NIXOS:
    case SHENG_CARD_STYLE_HERO_ANDROID:
        draw_hero_card(gfx, ui, idx);
        break;
    case SHENG_CARD_STYLE_DOCK:
    case SHENG_CARD_STYLE_GEN_PAGER:
    case SHENG_CARD_STYLE_BACK_PILL:
        draw_capsule_button(gfx, ui, idx);
        break;
    case SHENG_CARD_STYLE_GEN_ROW:
        draw_gen_row_card(gfx, ui, idx);
        break;
    }
}

/* [Quiet Footer / Status Pill] */
VOID sheng_ui_draw_footer(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    UINT32 fy;
    if (!gfx || !ui) {
        return;
    }
    fy = (ui->view == SHENG_VIEW_MAIN)
        ? ui->footer_y
        : (ui->gen_pager_y + ui->gen_pager_h + (ui->compact_mode ? 20U : 36U));

    if (!sheng_gfx_begin_region(gfx, ui->panel_w, ui->footer_h, SHENG_COL_BG)) {
        return;
    }

    if (ui->status_msg[0] != '\0') {
        SHENG_COLOR bg = ui->status_is_error ? SHENG_COL_ERR_BG : SHENG_COL_PILL_BG;
        SHENG_COLOR bd = ui->status_is_error ? SHENG_COL_ERR_BORDER : SHENG_COL_PILL_BORDER_ACT;
        SHENG_COLOR fg = ui->status_is_error ? SHENG_COL_ERR_TEXT : SHENG_COL_NIX_BORDER;
        UINT32 tw = sheng_font_measure(ui->font_caption, ui->status_msg, 0);
        INT32 pw = (INT32)tw + (ui->compact_mode ? 48 : 72);
        INT32 ph = (INT32)ui->footer_h - 8;
        INT32 px;

        if (pw > (INT32)ui->panel_w) {
            pw = (INT32)ui->panel_w;
        }
        px = ((INT32)ui->panel_w - pw) / 2;

        sheng_surf_round_rect(
            &gfx->surface,
            px,
            4,
            pw,
            ph,
            ph / 2,
            (INT32)ui->border_norm_w,
            bg,
            bd);
        INT32 status_max_w = pw - 24;
        if (status_max_w > 0) {
            UINT32 draw_tw = (tw > (UINT32)status_max_w) ? (UINT32)status_max_w : tw;
            sheng_surf_draw_inter(
                &gfx->surface,
                px + (pw - (INT32)draw_tw) / 2,
                sheng_font_cap_y(ui->font_caption, 4, ph),
                ui->status_msg,
                ui->font_caption,
                0,
                fg,
                status_max_w);
        }
    } else {
        const char *hint = "Tap to select   \xC2\xB7   Volume +/- navigate   \xC2\xB7   Power confirm";
        INT32 hint_max_w = (INT32)ui->panel_w - 16;
        if (hint_max_w > 0) {
            UINT32 tw = sheng_font_measure(ui->font_caption, hint, 0);
            if (tw > (UINT32)hint_max_w) {
                tw = (UINT32)hint_max_w;
            }
            INT32 tx = ((INT32)ui->panel_w - (INT32)tw) / 2;
            sheng_surf_draw_inter(
                &gfx->surface,
                tx,
                sheng_font_cap_y(ui->font_caption, 0, (INT32)ui->footer_h),
                hint,
                ui->font_caption,
                0,
                SHENG_COL_FOOTER_QUIET,
                hint_max_w);
        }
    }

    sheng_gfx_commit_region(gfx, ui->panel_x, fy);
}

VOID sheng_ui_draw_full(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    UINT32 i;
    if (!gfx || !ui) {
        return;
    }

    /* Clear screen to pure black before laying out full view switch (no SetMode/ClearScreen). */
    sheng_gfx_fill_screen(gfx, SHENG_COL_BG);
    draw_header(gfx, ui);

    for (i = 0; i < ui->card_count; i++) {
        sheng_ui_draw_card(gfx, ui, i);
    }

    sheng_ui_draw_footer(gfx, ui);
}
