/* 引导页、世代索引和恢复工具共用热区及按键焦点。 */
#ifndef SHENG_UI_H
#define SHENG_UI_H

#include "sheng_gfx.h"
#include "sheng_bls.h"

#define SHENG_UI_GEN_PER_PAGE 5U
#define SHENG_UI_MAX_CARDS (SHENG_UI_GEN_PER_PAGE + 3U)

typedef enum {
    SHENG_VIEW_MAIN,
    SHENG_VIEW_GENERATIONS,
    SHENG_VIEW_TOOLS
} SHENG_UI_VIEW;

typedef enum {
    SHENG_CARD_BOOT_DEFAULT_NIXOS, SHENG_CARD_BOOT_ANDROID_A,
    SHENG_CARD_SWITCH_SYSTEM, SHENG_CARD_OPEN_GENERATIONS, SHENG_CARD_OPEN_TOOLS,
    SHENG_CARD_UBOOT_MENU, SHENG_CARD_REBOOT, SHENG_CARD_BOOT_NIXOS_ENTRY,
    SHENG_CARD_SELECT_ENTRY, SHENG_CARD_NEXT_GEN_PAGE, SHENG_CARD_BACK_TO_MAIN
} SHENG_CARD_ACTION;

typedef struct {
    SHENG_CARD_ACTION action;
    INT32 entry_idx;
} SHENG_UI_CARD;

typedef struct {
    SHENG_RECT canvas, identity, detail, art, footer, divider, index_heading;
    SHENG_FONT_ID display, heading, body, small;
    BOOLEAN narrow;
    UINT32 per_page;

    const SHENG_BLS_CATALOG *catalog;
    SHENG_UI_VIEW view;
    BOOLEAN android;
    UINT32 gen_page, gen_total_pages, gen_entry;
    UINT32 card_count, selected;
    BOOLEAN keyboard_focus, pressed;
    SHENG_UI_CARD cards[SHENG_UI_MAX_CARDS];
    SHENG_RECT card_rects[SHENG_UI_MAX_CARDS];

    BOOLEAN countdown_active;
    UINT32 countdown_secs;
    BOOLEAN nested_mode;
    char status_msg[112];
    BOOLEAN status_is_error;
} SHENG_UI_STATE;

VOID sheng_ui_compute_layout(SHENG_UI_STATE *ui, UINT32 screen_w, UINT32 screen_h);
UINT32 sheng_ui_required_scratch_pixels(const SHENG_UI_STATE *ui);
VOID sheng_ui_build_cards(SHENG_UI_STATE *ui, const SHENG_BLS_CATALOG *cat);
VOID sheng_ui_draw_full(SHENG_GFX *gfx, const SHENG_UI_STATE *ui);
VOID sheng_ui_draw_stage(SHENG_GFX *gfx, const SHENG_UI_STATE *ui);
VOID sheng_ui_draw_card(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx);
VOID sheng_ui_draw_footer(SHENG_GFX *gfx, const SHENG_UI_STATE *ui);

#endif
