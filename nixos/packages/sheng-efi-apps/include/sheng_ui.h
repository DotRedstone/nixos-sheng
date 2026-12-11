/*
 * High-DPI touch-friendly UI layout, card hit-testing, and partial-Blt renderer
 * shared between sheng-boot-ui.efi and the host off-screen PNG preview tool.
 */
#ifndef SHENG_UI_H
#define SHENG_UI_H

#include "sheng_gfx.h"
#include "sheng_bls.h"

#define SHENG_UI_MAX_CARDS 6U
#define SHENG_UI_GEN_PER_PAGE 4U

typedef enum {
    SHENG_VIEW_MAIN        = 0,
    SHENG_VIEW_GENERATIONS = 1
} SHENG_UI_VIEW;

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
    SHENG_CARD_ACTION action;
    INT32             entry_idx;   /* index in catalog.nixos_entries when applicable */
    char              title[96];
    char              subtitle[112];
    char              badge[24];
    BOOLEAN           accent_badge;
    BOOLEAN           secondary_tone;
} SHENG_UI_CARD;

typedef struct {
    /* Screen & dynamic layout metrics */
    UINT32 panel_x;
    UINT32 panel_w;
    UINT32 header_y;
    UINT32 header_h;
    UINT32 pill_x;
    UINT32 pill_y;
    UINT32 pill_w;
    UINT32 pill_h;
    UINT32 list_y;
    UINT32 card_h;
    UINT32 card_gap;
    UINT32 card_radius;
    UINT32 border_sel_w;
    UINT32 border_norm_w;
    UINT32 footer_y;
    UINT32 footer_h;
    UINT32 title_scale;
    UINT32 card_title_scale;
    UINT32 body_scale;

    /* View & state */
    SHENG_UI_VIEW view;
    UINT32        gen_page;
    UINT32        card_count;
    UINT32        selected;
    SHENG_UI_CARD cards[SHENG_UI_MAX_CARDS];
    SHENG_RECT    card_rects[SHENG_UI_MAX_CARDS];

    /* Runtime flags */
    BOOLEAN       countdown_active;
    UINT32        countdown_secs;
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
