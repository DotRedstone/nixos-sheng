/*
 * Obsidian Glass high-DPI dual-OS Hero layout, Utility Dock, Generations subpage,
 * touch hit-testing, and partial dirty-region GOP Blt renderer.
 */
#ifndef SHENG_UI_H
#define SHENG_UI_H

#include "sheng_gfx.h"
#include "sheng_bls.h"

#define SHENG_UI_MAX_CARDS    7U
#define SHENG_UI_GEN_PER_PAGE 5U

typedef enum {
    SHENG_VIEW_MAIN        = 0,
    SHENG_VIEW_GENERATIONS = 1
} SHENG_UI_VIEW;

typedef enum {
    SHENG_CARD_STYLE_HERO_NIXOS   = 0,
    SHENG_CARD_STYLE_HERO_ANDROID = 1,
    SHENG_CARD_STYLE_DOCK         = 2,
    SHENG_CARD_STYLE_GEN_ROW      = 3,
    SHENG_CARD_STYLE_GEN_PAGER    = 4,
    SHENG_CARD_STYLE_BACK_PILL    = 5
} SHENG_CARD_STYLE;

typedef enum {
    SHENG_DOCK_ICON_NONE        = 0,
    SHENG_DOCK_ICON_GENERATIONS = 1,
    SHENG_DOCK_ICON_UBOOT       = 2,
    SHENG_DOCK_ICON_REBOOT      = 3,
    SHENG_DOCK_ICON_BACK        = 4
} SHENG_DOCK_ICON_ID;

typedef enum {
    SHENG_CARD_BOOT_DEFAULT_NIXOS = 0,
    SHENG_CARD_BOOT_ANDROID_A     = 1,
    SHENG_CARD_OPEN_GENERATIONS   = 2,
    SHENG_CARD_UBOOT_MENU         = 3,
    SHENG_CARD_REBOOT             = 4,
    SHENG_CARD_BOOT_NIXOS_ENTRY   = 5,
    SHENG_CARD_NEXT_GEN_PAGE      = 6,
    SHENG_CARD_BACK_TO_MAIN       = 7
} SHENG_CARD_ACTION;

typedef struct {
    SHENG_CARD_ACTION  action;
    SHENG_CARD_STYLE   style;
    SHENG_DOCK_ICON_ID icon_id;
    INT32              entry_idx;
    char               title[96];
    char               subtitle[112];
    char               badge[24];
    BOOLEAN            is_active_gen;
} SHENG_UI_CARD;

typedef struct {
    /* Responsive font selection (native 3048x2032 vs compact <1800px) */
    SHENG_FONT_ID font_display;
    SHENG_FONT_ID font_title;
    SHENG_FONT_ID font_body;
    SHENG_FONT_ID font_caption;
    BOOLEAN       compact_mode;

    /* Shared panel geometry */
    UINT32 panel_x;
    UINT32 panel_w;
    UINT32 header_y;
    UINT32 header_h;
    UINT32 pill_x;
    UINT32 pill_y;
    UINT32 pill_w;
    UINT32 pill_h;
    UINT32 pill_radius;

    /* Main view: side-by-side Dual-OS Hero Cards + Floating Utility Dock */
    UINT32 hero_y;
    UINT32 hero_w;
    UINT32 hero_h;
    UINT32 hero_gap;
    UINT32 hero_radius;
    UINT32 logo_size;

    UINT32 dock_y;
    UINT32 dock_h;
    UINT32 dock_gap;
    UINT32 dock_radius;
    UINT32 dock_icon_size;

    /* Generations subpage: Back pill + glass list rows + optional pager */
    UINT32 gen_header_y;
    UINT32 gen_list_y;
    UINT32 gen_row_h;
    UINT32 gen_row_gap;
    UINT32 gen_row_radius;
    UINT32 gen_pager_y;
    UINT32 gen_pager_w;
    UINT32 gen_pager_h;
    UINT32 back_pill_w;
    UINT32 back_pill_h;

    /* Footer */
    UINT32 footer_y;
    UINT32 footer_h;
    UINT32 border_sel_w;
    UINT32 border_norm_w;

    /* View & interactive state */
    SHENG_UI_VIEW view;
    UINT32        gen_page;
    UINT32        gen_total_pages;
    UINT32        gen_total_count;
    UINT32        card_count;
    UINT32        selected;
    SHENG_UI_CARD cards[SHENG_UI_MAX_CARDS];
    SHENG_RECT    card_rects[SHENG_UI_MAX_CARDS];

    /* Runtime flags */
    BOOLEAN       countdown_active;
    UINT32        countdown_secs;
    UINT32        countdown_total_secs;
    BOOLEAN       touch_available;
    BOOLEAN       nested_mode;
    char          status_msg[112];
    BOOLEAN       status_is_error;
} SHENG_UI_STATE;

/* [Layout & State Management] */
VOID sheng_ui_compute_layout(SHENG_UI_STATE *ui, UINT32 screen_w, UINT32 screen_h);
UINT32 sheng_ui_required_scratch_pixels(const SHENG_UI_STATE *ui);
VOID sheng_ui_build_cards(SHENG_UI_STATE *ui, const SHENG_BLS_CATALOG *cat);

/* [Partial Dirty-Region Rendering via GOP Blt] */
VOID sheng_ui_draw_full(SHENG_GFX *gfx, const SHENG_UI_STATE *ui);
VOID sheng_ui_draw_pill(SHENG_GFX *gfx, const SHENG_UI_STATE *ui);
VOID sheng_ui_draw_card(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx);
VOID sheng_ui_draw_footer(SHENG_GFX *gfx, const SHENG_UI_STATE *ui);

#endif /* SHENG_UI_H */
