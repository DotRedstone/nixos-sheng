/*
 * Sheng Boot UI layout builder and local dirty-region GOP Blt renderer.
 * Pure integer arithmetic; zero external dependencies; zero OutputString calls.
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

/* [Dynamic Layout Calculation] */
VOID sheng_ui_compute_layout(SHENG_UI_STATE *ui, UINT32 screen_w, UINT32 screen_h)
{
    UINT32 margin_x;
    UINT32 header_gap;
    UINT32 footer_gap;
    UINT32 stack_h;
    UINT32 total_h;
    UINT32 top_y;

    if (!ui) {
        return;
    }

    if (screen_h >= 1800U && screen_w >= 2200U) {
        /* Native 3048x2032 high-DPI tablet profile */
        ui->title_scale = 5U;
        ui->card_title_scale = 4U;
        ui->body_scale = 3U;
        ui->header_h = 168U;
        header_gap = 48U;
        ui->card_h = 180U;
        ui->card_gap = 24U;
        ui->card_radius = 28U;
        ui->border_sel_w = 4U;
        ui->border_norm_w = 2U;
        footer_gap = 44U;
        ui->footer_h = 104U;
        margin_x = 140U;
        ui->panel_w = (screen_w > 2U * margin_x) ? (screen_w - 2U * margin_x) : screen_w;
        if (ui->panel_w > 1840U) {
            ui->panel_w = 1840U;
        }
        ui->pill_w = 560U;
        ui->pill_h = 88U;
    } else if (screen_h >= 960U && screen_w >= 1200U) {
        /* Standard 1080p / mid-DPI fallback */
        ui->title_scale = 3U;
        ui->card_title_scale = 3U;
        ui->body_scale = 2U;
        ui->header_h = 108U;
        header_gap = 28U;
        ui->card_h = 108U;
        ui->card_gap = 14U;
        ui->card_radius = 18U;
        ui->border_sel_w = 3U;
        ui->border_norm_w = 2U;
        footer_gap = 24U;
        ui->footer_h = 64U;
        margin_x = 64U;
        ui->panel_w = (screen_w > 2U * margin_x) ? (screen_w - 2U * margin_x) : screen_w;
        if (ui->panel_w > 1120U) {
            ui->panel_w = 1120U;
        }
        ui->pill_w = 360U;
        ui->pill_h = 56U;
    } else {
        /* Compact framebuffer fallback */
        ui->title_scale = 2U;
        ui->card_title_scale = 2U;
        ui->body_scale = 1U;
        ui->header_h = 68U;
        header_gap = 16U;
        ui->card_h = 68U;
        ui->card_gap = 10U;
        ui->card_radius = 12U;
        ui->border_sel_w = 2U;
        ui->border_norm_w = 1U;
        footer_gap = 16U;
        ui->footer_h = 44U;
        margin_x = 24U;
        ui->panel_w = (screen_w > 2U * margin_x) ? (screen_w - 2U * margin_x) : screen_w;
        ui->pill_w = 220U;
        ui->pill_h = 36U;
    }

    ui->panel_x = (screen_w > ui->panel_w) ? ((screen_w - ui->panel_w) / 2U) : 0U;

    /* Reserve room for up to 6 cards (Generations subpage with pager + Back). */
    stack_h = SHENG_UI_MAX_CARDS * ui->card_h + (SHENG_UI_MAX_CARDS - 1U) * ui->card_gap;
    total_h = ui->header_h + header_gap + stack_h + footer_gap + ui->footer_h;
    if (total_h > screen_h && ui->card_h > 48U) {
        UINT32 excess = total_h - screen_h + 24U;
        UINT32 trim = (excess + SHENG_UI_MAX_CARDS - 1U) / SHENG_UI_MAX_CARDS;
        if (trim < ui->card_h - 48U) {
            ui->card_h -= trim;
        } else {
            ui->card_h = 48U;
        }
        stack_h = SHENG_UI_MAX_CARDS * ui->card_h + (SHENG_UI_MAX_CARDS - 1U) * ui->card_gap;
        total_h = ui->header_h + header_gap + stack_h + footer_gap + ui->footer_h;
    }

    top_y = (screen_h > total_h) ? ((screen_h - total_h) / 2U) : 16U;
    ui->header_y = top_y;
    ui->list_y = ui->header_y + ui->header_h + header_gap;
    ui->footer_y = ui->list_y + stack_h + footer_gap;

    if (ui->pill_w > ui->panel_w / 2U) {
        ui->pill_w = ui->panel_w / 2U;
    }
    ui->pill_x = ui->panel_x + ui->panel_w - ui->pill_w;
    ui->pill_y = ui->header_y + (ui->header_h > ui->pill_h ? (ui->header_h - ui->pill_h) / 2U : 0U);
}

UINT32 sheng_ui_required_scratch_pixels(const SHENG_UI_STATE *ui)
{
    UINT32 max_h;
    if (!ui) {
        return 0;
    }
    max_h = ui->card_h;
    if (ui->header_h > max_h) {
        max_h = ui->header_h;
    }
    if (ui->footer_h > max_h) {
        max_h = ui->footer_h;
    }
    return ui->panel_w * max_h;
}

/* [Card List Construction & Hit-Rectangles] */
static VOID populate_card_rects(SHENG_UI_STATE *ui)
{
    UINT32 i;
    for (i = 0; i < SHENG_UI_MAX_CARDS; i++) {
        if (i < ui->card_count) {
            ui->card_rects[i].x = (INT32)ui->panel_x;
            ui->card_rects[i].y = (INT32)(ui->list_y + i * (ui->card_h + ui->card_gap));
            ui->card_rects[i].w = (INT32)ui->panel_w;
            ui->card_rects[i].h = (INT32)ui->card_h;
        } else {
            ui->card_rects[i].x = 0;
            ui->card_rects[i].y = 0;
            ui->card_rects[i].w = 0;
            ui->card_rects[i].h = 0;
        }
    }
}

VOID sheng_ui_build_cards(SHENG_UI_STATE *ui, const SHENG_BLS_CATALOG *cat)
{
    UINT32 n = 0;

    if (!ui || !cat) {
        return;
    }

    if (ui->view == SHENG_VIEW_MAIN) {
        /* Card 0: NixOS (Default Generation) */
        SHENG_UI_CARD *c = &ui->cards[n++];
        c->action = SHENG_CARD_BOOT_DEFAULT_NIXOS;
        c->entry_idx = cat->default_nixos_idx;
        ui_strcpy(c->title, sizeof(c->title), "NixOS");
        if (cat->default_nixos_idx >= 0 && (UINT32)cat->default_nixos_idx < cat->nixos_count) {
            const SHENG_BLS_ENTRY *def = &cat->nixos_entries[cat->default_nixos_idx];
            ui_strcpy(c->subtitle, sizeof(c->subtitle), def->title);
            if (!def->has_gen_num && def->version[0] != '\0') {
                ui_strcat(c->subtitle, sizeof(c->subtitle), "  |  ");
                ui_strcat(c->subtitle, sizeof(c->subtitle), def->version);
            }
        } else {
            ui_strcpy(c->subtitle, sizeof(c->subtitle), "Chainload default systemd-boot entry");
        }
        ui_strcpy(c->badge, sizeof(c->badge), "DEFAULT");
        c->accent_badge = TRUE;
        c->secondary_tone = FALSE;

        /* Card 1: Android A */
        c = &ui->cards[n++];
        c->action = SHENG_CARD_BOOT_ANDROID_A;
        c->entry_idx = -1;
        ui_strcpy(c->title, sizeof(c->title), "Android A");
        if (ui->nested_mode) {
            ui_strcpy(c->subtitle, sizeof(c->subtitle),
                      "Stage /SHENG/NEXT.ENV and cold reset to Android A");
        } else {
            ui_strcpy(c->subtitle, sizeof(c->subtitle),
                      "Direct boot Android A-slot via U-Boot handoff");
        }
        ui_strcpy(c->badge, sizeof(c->badge), "SLOT A");
        c->accent_badge = FALSE;
        c->secondary_tone = FALSE;

        /* Card 2: NixOS Generations */
        c = &ui->cards[n++];
        c->action = SHENG_CARD_OPEN_GENERATIONS;
        c->entry_idx = -1;
        ui_strcpy(c->title, sizeof(c->title), "NixOS Generations");
        if (cat->nixos_count > 0) {
            ui_strcpy(c->subtitle, sizeof(c->subtitle), "Select from ");
            ui_strcat_u32(c->subtitle, sizeof(c->subtitle), cat->nixos_count);
            ui_strcat(c->subtitle, sizeof(c->subtitle),
                      cat->nixos_count == 1U ? " installed NixOS entry" : " installed NixOS entries");
        } else {
            ui_strcpy(c->subtitle, sizeof(c->subtitle), "Inspect discovered NixOS BLS entries");
        }
        ui_strcpy(c->badge, sizeof(c->badge), "LIST >");
        c->accent_badge = FALSE;
        c->secondary_tone = FALSE;

        /* Card 3: U-Boot Menu (only when running top-level under U-Boot, never nested). */
        if (!ui->nested_mode) {
            c = &ui->cards[n++];
            c->action = SHENG_CARD_UBOOT_MENU;
            c->entry_idx = -1;
            ui_strcpy(c->title, sizeof(c->title), "U-Boot Menu");
            ui_strcpy(c->subtitle, sizeof(c->subtitle), "Return to U-Boot console and recovery menu");
            ui_strcpy(c->badge, sizeof(c->badge), "U-BOOT");
            c->accent_badge = FALSE;
            c->secondary_tone = TRUE;
        }

        /* Last Card: Reboot */
        c = &ui->cards[n++];
        c->action = SHENG_CARD_REBOOT;
        c->entry_idx = -1;
        ui_strcpy(c->title, sizeof(c->title), "Reboot");
        ui_strcpy(c->subtitle, sizeof(c->subtitle), "Cold reset device via UEFI ResetSystem");
        ui_strcpy(c->badge, sizeof(c->badge), "RESET");
        c->accent_badge = FALSE;
        c->secondary_tone = TRUE;
    } else {
        /* Generations Subpage */
        UINT32 total = cat->nixos_count;
        UINT32 total_pages = (total == 0) ? 1U : ((total + SHENG_UI_GEN_PER_PAGE - 1U) / SHENG_UI_GEN_PER_PAGE);
        UINT32 start;
        UINT32 i;
        SHENG_UI_CARD *c;

        if (ui->gen_page >= total_pages) {
            ui->gen_page = 0;
        }
        start = ui->gen_page * SHENG_UI_GEN_PER_PAGE;

        for (i = 0; i < SHENG_UI_GEN_PER_PAGE && (start + i) < total; i++) {
            const SHENG_BLS_ENTRY *e = &cat->nixos_entries[start + i];
            c = &ui->cards[n++];
            c->action = SHENG_CARD_BOOT_NIXOS_ENTRY;
            c->entry_idx = (INT32)(start + i);
            ui_strcpy(c->title, sizeof(c->title), e->title);
            if (e->version[0] != '\0') {
                ui_strcpy(c->subtitle, sizeof(c->subtitle), "ver ");
                ui_strcat(c->subtitle, sizeof(c->subtitle), e->version);
                ui_strcat(c->subtitle, sizeof(c->subtitle), "  |  ");
                ui_strcat(c->subtitle, sizeof(c->subtitle), e->filename);
            } else {
                ui_strcpy(c->subtitle, sizeof(c->subtitle), e->filename);
            }
            if (e->is_default) {
                ui_strcpy(c->badge, sizeof(c->badge), "DEFAULT");
                c->accent_badge = TRUE;
            } else if (e->has_gen_num) {
                ui_strcpy(c->badge, sizeof(c->badge), "GEN #");
                ui_strcat_u32(c->badge, sizeof(c->badge), (UINT32)e->gen_num);
                c->accent_badge = FALSE;
            } else {
                ui_strcpy(c->badge, sizeof(c->badge), "BASE");
                c->accent_badge = FALSE;
            }
            c->secondary_tone = FALSE;
        }

        if (total_pages > 1U) {
            UINT32 next_page = (ui->gen_page + 1U) % total_pages;
            c = &ui->cards[n++];
            c->action = SHENG_CARD_NEXT_GEN_PAGE;
            c->entry_idx = -1;
            ui_strcpy(c->title, sizeof(c->title), "More Generations");
            ui_strcpy(c->subtitle, sizeof(c->subtitle), "Switch to page ");
            ui_strcat_u32(c->subtitle, sizeof(c->subtitle), next_page + 1U);
            ui_strcat(c->subtitle, sizeof(c->subtitle), " of ");
            ui_strcat_u32(c->subtitle, sizeof(c->subtitle), total_pages);
            ui_strcpy(c->badge, sizeof(c->badge), "PAGE >");
            c->accent_badge = FALSE;
            c->secondary_tone = TRUE;
        }

        /* Explicit Back to Main Menu card (no Esc key required). */
        c = &ui->cards[n++];
        c->action = SHENG_CARD_BACK_TO_MAIN;
        c->entry_idx = -1;
        ui_strcpy(c->title, sizeof(c->title), "Back to Main Menu");
        ui_strcpy(c->subtitle, sizeof(c->subtitle), "Return to OS selection screen");
        ui_strcpy(c->badge, sizeof(c->badge), "< BACK");
        c->accent_badge = FALSE;
        c->secondary_tone = TRUE;
    }

    ui->card_count = n;
    if (ui->selected >= ui->card_count && ui->card_count > 0) {
        ui->selected = ui->card_count - 1U;
    }
    populate_card_rects(ui);
}

/* [Local Region Renderers] */
static VOID paint_pill_into_surface(
    SHENG_SURFACE *s,
    const SHENG_UI_STATE *ui,
    INT32 ox,
    INT32 oy)
{
    char pill_text[48];
    SHENG_COLOR fill;
    SHENG_COLOR border;
    SHENG_COLOR fg;
    UINT32 text_w;
    INT32 tx;
    INT32 ty;
    INT32 radius;

    if (ui->view == SHENG_VIEW_GENERATIONS) {
        ui_strcpy(pill_text, sizeof(pill_text), "Generations");
        fill = SHENG_COL_PILL_BG;
        border = SHENG_COL_BORDER_NORM;
        fg = SHENG_COL_ACCENT;
    } else if (ui->countdown_active) {
        ui_strcpy(pill_text, sizeof(pill_text), "Auto-boot in ");
        ui_strcat_u32(pill_text, sizeof(pill_text), ui->countdown_secs);
        ui_strcat(pill_text, sizeof(pill_text), "s");
        fill = SHENG_COL_PILL_SEL_BG;
        border = SHENG_COL_BORDER_SEL;
        fg = SHENG_COL_ACCENT;
    } else {
        ui_strcpy(pill_text, sizeof(pill_text), "Timer paused");
        fill = SHENG_COL_CARD_ALT;
        border = SHENG_COL_BORDER_NORM;
        fg = SHENG_COL_TEXT_MUTED;
    }

    radius = (INT32)(ui->pill_h / 2U);
    sheng_surf_round_rect(
        s,
        ox,
        oy,
        (INT32)ui->pill_w,
        (INT32)ui->pill_h,
        radius,
        (INT32)ui->border_norm_w,
        fill,
        border);

    text_w = sheng_text_width(pill_text, ui->body_scale);
    tx = ox + ((ui->pill_w > text_w) ? (INT32)((ui->pill_w - text_w) / 2U) : 12);
    ty = oy + ((ui->pill_h > SHENG_FONT_H * ui->body_scale)
               ? (INT32)((ui->pill_h - SHENG_FONT_H * ui->body_scale) / 2U) : 4);
    sheng_surf_draw_text(s, tx, ty, pill_text, ui->body_scale, fg, (INT32)ui->pill_w - 24);
}

static VOID draw_header(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    const char *heading;
    const char *sub;
    INT32 text_x;
    INT32 title_y;
    INT32 sub_y;
    INT32 dot_w;
    INT32 dot_h;
    INT32 max_left_w;

    if (!sheng_gfx_begin_region(gfx, ui->panel_w, ui->header_h, SHENG_COL_BG)) {
        return;
    }

    heading = (ui->view == SHENG_VIEW_MAIN) ? "Sheng Boot" : "NixOS Generations";
    sub = (ui->view == SHENG_VIEW_MAIN)
        ? "Xiaomi Pad 6S Pro  |  UEFI Boot Manager"
        : "Select a generation to boot via systemd-boot";

    dot_w = (INT32)(ui->body_scale * 4U);
    dot_h = (INT32)(SHENG_FONT_H * ui->title_scale + SHENG_FONT_H * ui->body_scale);
    if (dot_h > (INT32)ui->header_h - 16) {
        dot_h = (INT32)ui->header_h - 16;
    }
    sheng_surf_round_rect(
        &gfx->surface,
        4,
        (INT32)((ui->header_h - (UINT32)dot_h) / 2U),
        dot_w,
        dot_h,
        dot_w / 2,
        0,
        SHENG_COL_BORDER_SEL,
        SHENG_COL_BORDER_SEL);

    text_x = dot_w + (INT32)(ui->body_scale * 10U);
    title_y = (INT32)((ui->header_h > (SHENG_FONT_H * ui->title_scale + SHENG_FONT_H * ui->body_scale + 16U))
                      ? ((ui->header_h - (SHENG_FONT_H * ui->title_scale + SHENG_FONT_H * ui->body_scale + 12U)) / 2U)
                      : 4U);
    sub_y = title_y + (INT32)(SHENG_FONT_H * ui->title_scale) + 12;
    max_left_w = (INT32)(ui->panel_w - ui->pill_w) - text_x - 32;

    sheng_surf_draw_text(&gfx->surface, text_x, title_y, heading, ui->title_scale,
                         SHENG_COL_TEXT_BRIGHT, max_left_w);
    sheng_surf_draw_text(&gfx->surface, text_x, sub_y, sub, ui->body_scale,
                         SHENG_COL_TEXT_MUTED, max_left_w);

    paint_pill_into_surface(
        &gfx->surface,
        ui,
        (INT32)(ui->pill_x - ui->panel_x),
        (INT32)(ui->pill_y - ui->header_y));

    sheng_gfx_commit_region(gfx, ui->panel_x, ui->header_y);
}

VOID sheng_ui_draw_pill(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    if (!gfx || !ui) {
        return;
    }
    if (!sheng_gfx_begin_region(gfx, ui->pill_w, ui->pill_h, SHENG_COL_BG)) {
        return;
    }
    paint_pill_into_surface(&gfx->surface, ui, 0, 0);
    sheng_gfx_commit_region(gfx, ui->pill_x, ui->pill_y);
}

VOID sheng_ui_draw_card(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx)
{
    const SHENG_UI_CARD *card;
    BOOLEAN sel;
    SHENG_COLOR fill;
    SHENG_COLOR border;
    SHENG_COLOR title_fg;
    SHENG_COLOR sub_fg;
    INT32 bw;
    INT32 pad_x;
    INT32 bar_w;
    INT32 bar_h;
    INT32 bar_x;
    INT32 bar_y;
    INT32 text_x;
    INT32 title_h;
    INT32 sub_h;
    INT32 gap_y;
    INT32 title_y;
    INT32 sub_y;
    INT32 badge_w = 0;
    INT32 badge_h = 0;
    INT32 badge_x = 0;
    INT32 badge_y = 0;
    INT32 max_text_w;

    if (!gfx || !ui || idx >= ui->card_count) {
        return;
    }

    card = &ui->cards[idx];
    sel = (idx == ui->selected) ? TRUE : FALSE;

    if (!sheng_gfx_begin_region(gfx, ui->panel_w, ui->card_h, SHENG_COL_BG)) {
        return;
    }

    if (sel) {
        fill = SHENG_COL_CARD_SEL;
        border = SHENG_COL_BORDER_SEL;
        title_fg = SHENG_COL_TEXT_BRIGHT;
        sub_fg = SHENG_COL_TEXT_SEL_SUB;
        bw = (INT32)ui->border_sel_w;
    } else {
        fill = card->secondary_tone ? SHENG_COL_CARD_ALT : SHENG_COL_CARD_BG;
        border = SHENG_COL_BORDER_NORM;
        title_fg = SHENG_COL_TEXT_NORMAL;
        sub_fg = SHENG_COL_TEXT_MUTED;
        bw = (INT32)ui->border_norm_w;
    }

    sheng_surf_round_rect(
        &gfx->surface,
        0,
        0,
        (INT32)ui->panel_w,
        (INT32)ui->card_h,
        (INT32)ui->card_radius,
        bw,
        fill,
        border);

    /* Left focus accent bar inside selected card. */
    bar_w = (INT32)(ui->body_scale * 3U + 1U);
    bar_x = (INT32)(ui->card_radius - 2U);
    bar_h = (INT32)(ui->card_h * 55U / 100U);
    bar_y = (INT32)((ui->card_h - (UINT32)bar_h) / 2U);
    if (sel) {
        sheng_surf_round_rect(
            &gfx->surface,
            bar_x,
            bar_y,
            bar_w,
            bar_h,
            bar_w / 2,
            0,
            SHENG_COL_ACCENT_BAR,
            SHENG_COL_ACCENT_BAR);
    }

    pad_x = bar_x + bar_w + (INT32)(ui->body_scale * 10U);
    text_x = pad_x;

    /* Right-side badge capsule. */
    if (card->badge[0] != '\0') {
        UINT32 tw = sheng_text_width(card->badge, ui->body_scale);
        INT32 bx_pad = (INT32)(ui->body_scale * 12U);
        SHENG_COLOR b_fill = (sel || card->accent_badge) ? SHENG_COL_PILL_SEL_BG : SHENG_COL_PILL_BG;
        SHENG_COLOR b_border = (sel || card->accent_badge) ? SHENG_COL_BORDER_SEL : SHENG_COL_BORDER_NORM;
        SHENG_COLOR b_fg = (sel || card->accent_badge) ? SHENG_COL_ACCENT : SHENG_COL_TEXT_MUTED;

        badge_w = (INT32)tw + 2 * bx_pad;
        badge_h = (INT32)(SHENG_FONT_H * ui->body_scale + ui->body_scale * 8U);
        if (badge_h > (INT32)ui->card_h - 24) {
            badge_h = (INT32)ui->card_h - 24;
        }
        badge_x = (INT32)ui->panel_w - badge_w - (INT32)(ui->card_radius + 8U);
        badge_y = (INT32)((ui->card_h - (UINT32)badge_h) / 2U);

        sheng_surf_round_rect(
            &gfx->surface,
            badge_x,
            badge_y,
            badge_w,
            badge_h,
            badge_h / 2,
            (INT32)ui->border_norm_w,
            b_fill,
            b_border);
        sheng_surf_draw_text(
            &gfx->surface,
            badge_x + bx_pad,
            badge_y + (badge_h - (INT32)(SHENG_FONT_H * ui->body_scale)) / 2,
            card->badge,
            ui->body_scale,
            b_fg,
            badge_w - 8);
    }

    title_h = (INT32)(SHENG_FONT_H * ui->card_title_scale);
    sub_h = (INT32)(SHENG_FONT_H * ui->body_scale);
    gap_y = (INT32)(ui->body_scale * 4U);
    title_y = ((INT32)ui->card_h - (title_h + gap_y + sub_h)) / 2;
    if (title_y < 8) {
        title_y = 8;
    }
    sub_y = title_y + title_h + gap_y;

    max_text_w = (badge_w > 0 ? badge_x : (INT32)ui->panel_w - 24) - text_x - 28;
    sheng_surf_draw_text(&gfx->surface, text_x, title_y, card->title,
                         ui->card_title_scale, title_fg, max_text_w);
    sheng_surf_draw_text(&gfx->surface, text_x, sub_y, card->subtitle,
                         ui->body_scale, sub_fg, max_text_w);

    sheng_gfx_commit_region(gfx, (UINT32)ui->card_rects[idx].x, (UINT32)ui->card_rects[idx].y);
}

VOID sheng_ui_draw_footer(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    if (!gfx || !ui) {
        return;
    }
    if (!sheng_gfx_begin_region(gfx, ui->panel_w, ui->footer_h, SHENG_COL_BG)) {
        return;
    }

    if (ui->status_msg[0] != '\0') {
        SHENG_COLOR bg = ui->status_is_error ? SHENG_COL_ERR_BG : SHENG_COL_PILL_BG;
        SHENG_COLOR bd = ui->status_is_error ? SHENG_COL_ERR_BORDER : SHENG_COL_BORDER_SEL;
        SHENG_COLOR fg = ui->status_is_error ? SHENG_COL_ERR_TEXT : SHENG_COL_ACCENT;
        INT32 pad = (INT32)(ui->body_scale * 10U);
        INT32 ty = ((INT32)ui->footer_h - (INT32)(SHENG_FONT_H * ui->body_scale)) / 2;

        sheng_surf_round_rect(
            &gfx->surface,
            0,
            4,
            (INT32)ui->panel_w,
            (INT32)ui->footer_h - 8,
            (INT32)(ui->card_radius / 2U),
            (INT32)ui->border_norm_w,
            bg,
            bd);
        sheng_surf_draw_text(&gfx->surface, pad, ty, ui->status_msg, ui->body_scale,
                             fg, (INT32)ui->panel_w - 2 * pad);
    } else {
        const char *hint = ui->touch_available
            ? "Vol+/Vol- Select   |   Power Confirm   |   Touch Tap Card"
            : "Vol+/Vol- Select   |   Power Confirm   |   Touch Ready (no firmware ptr)";
        UINT32 tw = sheng_text_width(hint, ui->body_scale);
        INT32 tx = (ui->panel_w > tw) ? (INT32)((ui->panel_w - tw) / 2U) : 8;
        INT32 ty = ((INT32)ui->footer_h - (INT32)(SHENG_FONT_H * ui->body_scale)) / 2;

        sheng_surf_draw_text(&gfx->surface, tx, ty, hint, ui->body_scale,
                             SHENG_COL_TEXT_MUTED, (INT32)ui->panel_w - 16);
    }

    sheng_gfx_commit_region(gfx, ui->panel_x, ui->footer_y);
}

VOID sheng_ui_draw_full(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    UINT32 i;
    UINT32 stack_h;

    if (!gfx || !ui) {
        return;
    }

    draw_header(gfx, ui);

    /* Clear only the card stack rectangle to avoid leftover cards when switching views. */
    stack_h = SHENG_UI_MAX_CARDS * ui->card_h + (SHENG_UI_MAX_CARDS - 1U) * ui->card_gap;
    if (gfx->fill_fn) {
        gfx->fill_fn(gfx->backend_ctx, SHENG_COL_BG, ui->panel_x, ui->list_y, ui->panel_w, stack_h);
    }

    for (i = 0; i < ui->card_count; i++) {
        sheng_ui_draw_card(gfx, ui, i);
    }

    sheng_ui_draw_footer(gfx, ui);
}
