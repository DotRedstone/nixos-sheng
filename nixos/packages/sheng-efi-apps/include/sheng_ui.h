/* 引导页、世代索引和恢复工具共用热区及按键焦点。 */
#ifndef SHENG_UI_H
#define SHENG_UI_H

#include "sheng_gfx.h"
#include "sheng_bls.h"

#define SHENG_UI_GEN_PER_PAGE 5U
#define SHENG_UI_MAX_CARDS (SHENG_UI_GEN_PER_PAGE + 4U)
#define SHENG_UI_TOUCH_LAST_FRAME 3U

typedef enum {
    SHENG_VIEW_MAIN,
    SHENG_VIEW_GENERATIONS,
    SHENG_VIEW_TOOLS
} SHENG_UI_VIEW;

typedef enum {
    SHENG_CARD_BOOT_DEFAULT_NIXOS, SHENG_CARD_BOOT_ANDROID_A, SHENG_CARD_BOOT_UNIXNU,
    SHENG_CARD_OPEN_VERSIONS, SHENG_CARD_OPEN_TOOLS,
    SHENG_CARD_REBOOT, SHENG_CARD_BOOT_VERSION,
    SHENG_CARD_SELECT_ENTRY, SHENG_CARD_PREV_GEN_PAGE, SHENG_CARD_NEXT_GEN_PAGE, SHENG_CARD_BACK_TO_MAIN,
    SHENG_CARD_BOOT_LINUX_ENTRY, SHENG_CARD_PREV_SYSTEM_PAGE, SHENG_CARD_NEXT_SYSTEM_PAGE
} SHENG_CARD_ACTION;

typedef struct {
    SHENG_CARD_ACTION action;
    INT32 entry_idx;
} SHENG_UI_CARD;

typedef struct {
    const char *name;
    SHENG_CARD_ACTION action;
    const SHENG_BLS_ENTRY *entries;
    UINT32 count;
    INT32 default_index;
} SHENG_UI_SYSTEM;

typedef struct {
    SHENG_RECT canvas, systems, timer, footer;
    SHENG_FONT_ID display, heading, body, small;
    BOOLEAN narrow;
    UINT32 per_page;

    SHENG_UI_SYSTEM boot_systems[SHENG_BLS_MAX_ENTRIES+3];
    UINT32 system_count, system_page, system_pages;
    BOOLEAN curved_home, timer_on_curve;
    UINT32 versions_system, home_focus;
    SHENG_UI_VIEW view;
    UINT32 gen_page, gen_total_pages, gen_entry;
    BOOLEAN gen_visited;
    UINT8 page_offset[SHENG_BLS_MAX_ENTRIES];
    UINT32 card_count, selected;
    BOOLEAN keyboard_focus;
    INT32 pressed_card;
    INT32 press_x, press_y;
    UINT32 press_frame;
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
VOID sheng_ui_set_systems(SHENG_UI_STATE *ui, const SHENG_BLS_CATALOG *cat,
                         const SHENG_BLS_DISCOVERY *discovery);
VOID sheng_ui_build_cards(SHENG_UI_STATE *ui, const SHENG_BLS_CATALOG *cat);
VOID sheng_ui_draw_full(SHENG_GFX *gfx, const SHENG_UI_STATE *ui);
VOID sheng_ui_draw_stage(SHENG_GFX *gfx, const SHENG_UI_STATE *ui);
VOID sheng_ui_draw_focus(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx);
VOID sheng_ui_draw_card(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx);
VOID sheng_ui_draw_touch(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx);
INTN sheng_ui_hit_test(const SHENG_UI_STATE *ui, INT32 x, INT32 y);
VOID sheng_ui_draw_timer(SHENG_GFX *gfx, const SHENG_UI_STATE *ui);
VOID sheng_ui_draw_footer(SHENG_GFX *gfx, const SHENG_UI_STATE *ui);

#endif
