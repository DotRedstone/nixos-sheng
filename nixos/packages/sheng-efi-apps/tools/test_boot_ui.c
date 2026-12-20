/* 主机回归：运行实际 efi_main，用内存服务代替 GOP、ESP、计时器与重启。 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sheng_ui.h"

extern EFI_STATUS efi_main(EFI_HANDLE, EFI_SYSTEM_TABLE *);
extern void __real_sheng_ui_build_cards(SHENG_UI_STATE *, const SHENG_BLS_CATALOG *);

static SHENG_UI_STATE *menu;
static UINT32 fixture_count = 9;
static BOOLEAN partial_catalog, inherited_timeout;
static EFI_STATUS entry_write_status, entry_clear_status, timeout_status;
static BOOLEAN menu_suppressed;
static UINT8 reset_modes;
static BOOLEAN reject_mode;
static EFI_RESET_TYPE last_reset;
static unsigned loader_clears;
static unsigned quiet_handoffs;
static unsigned full_frames, blits, resets, ticks;
static char last_target[96];
static EFI_LOADED_IMAGE_PROTOCOL image;
static EFI_GRAPHICS_OUTPUT_MODE_INFORMATION info = {.HorizontalResolution=1024, .VerticalResolution=768};
static EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE mode = {.Info=&info};

void __wrap_sheng_ui_build_cards(SHENG_UI_STATE *ui, const SHENG_BLS_CATALOG *cat)
{
    __real_sheng_ui_build_cards(ui, cat);
    menu = ui;
}

static void sample_catalog(SHENG_BLS_CATALOG *cat, UINT32 count)
{
    sheng_bls_catalog_init(cat);
    cat->android_a_configured = TRUE;
    cat->nixos_count = cat->nixos_total = count;
    cat->default_nixos_idx = count > 6 ? 6 : count ? 0 : -1;
    for (UINT32 i = 0; i < count; i++) {
        SHENG_BLS_ENTRY *e = &cat->nixos_entries[i];
        snprintf(e->filename, sizeof(e->filename), "generation-%u.conf", i);
        snprintf(e->title, sizeof(e->title), "NixOS Generation %u", count-i);
        e->is_default = (INT32)i == cat->default_nixos_idx;
        e->has_gen_num = TRUE;
        e->gen_num = count-i;
    }
}

EFI_STATUS __wrap_sheng_bls_load_catalog_from_esp(EFI_BOOT_SERVICES *bs, EFI_HANDLE device, SHENG_BLS_CATALOG *cat,
                                                 SHENG_BLS_DISCOVERY *discovery)
{
    (void)bs; (void)device; (void)discovery;
    sample_catalog(cat, fixture_count);
    if (partial_catalog) {
        cat->nixos_total = 113;
        cat->nixos_entries[cat->default_nixos_idx].is_default = FALSE;
        cat->default_nixos_idx = -1;
    }
    return EFI_SUCCESS;
}

static void layout_checks(UINT32 w, UINT32 h)
{
    SHENG_UI_STATE ui = {0};
    SHENG_BLS_CATALOG cat;
    sheng_ui_compute_layout(&ui, w, h);
    UINT32 capacity = sheng_ui_required_scratch_pixels(&ui);
    sample_catalog(&cat, 2);
    sheng_ui_set_systems(&ui, &cat, NULL);
    sheng_ui_build_cards(&ui, &cat);
    SHENG_RECT stage = ui.systems;
    assert(sheng_ui_hit_test(&ui, stage.x, stage.y) == -1);
    assert(sheng_ui_hit_test(&ui, stage.x+stage.w-1, stage.y+stage.h-1) == -1);
    /* 从左到右必须依次经过 NixOS、空白接缝和 Android。 */
    int phase = 0;
    for (INT32 x = stage.x; x < stage.x+stage.w; x++) {
        INTN hit = sheng_ui_hit_test(&ui, x, stage.y+stage.h/2);
        if (phase == 0 && hit == 0) phase = 1;
        else if (phase == 1 && hit == -1) phase = 2;
        else if (phase == 2 && hit == 1) phase = 3;
        else assert(phase == 0 || (phase == 1 && hit == 0) ||
                    (phase == 2 && hit == -1) || (phase == 3 && hit == 1));
    }
    assert(phase == 3);
    for (UINT32 count = 0; count <= SHENG_BLS_MAX_ENTRIES; count++) {
        sample_catalog(&cat, count);
        sheng_ui_set_systems(&ui, &cat, NULL);
        ui.view = SHENG_VIEW_GENERATIONS;
        ui.gen_page = 0;
        sheng_ui_build_cards(&ui, &cat);
        for (UINT32 p = 0; p < ui.gen_total_pages; p++) {
            ui.gen_page = p;
            sheng_ui_build_cards(&ui, &cat);
            assert(ui.card_count && ui.card_count <= SHENG_UI_MAX_CARDS);
            assert(ui.cards[ui.card_count-1].action == SHENG_CARD_BACK_TO_MAIN ||
                   ui.cards[ui.card_count-1].action == SHENG_CARD_PREV_GEN_PAGE ||
                   ui.cards[ui.card_count-1].action == SHENG_CARD_NEXT_GEN_PAGE);
            if (count) {
                assert(ui.cards[0].action == SHENG_CARD_BOOT_VERSION);
                assert(ui.cards[0].entry_idx == cat.default_nixos_idx);
                for (UINT32 j = 1; j < ui.card_count && ui.cards[j].action == SHENG_CARD_BOOT_VERSION; j++) {
                    INT32 index = (INT32)(4*p+j-1);
                    assert(ui.cards[j].entry_idx == index+(index >= cat.default_nixos_idx));
                }
            }
            for (UINT32 i = 0; i < ui.card_count; i++) {
                SHENG_RECT r = ui.card_rects[i];
                assert(r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0);
                assert(r.x+r.w <= (INT32)w && r.y+r.h <= (INT32)h);
                assert((UINT32)r.w*(r.h < 96 ? (UINT32)r.h : 96U) <= capacity);
                for (UINT32 j = 0; j < i; j++) {
                    SHENG_RECT b = ui.card_rects[j];
                    assert(r.x >= b.x+b.w || b.x >= r.x+r.w || r.y >= b.y+b.h || b.y >= r.y+r.h);
                }
                assert(sheng_ui_hit_test(&ui, r.x+r.w/2, r.y+r.h/2) == (INTN)i);
            }
        }
    }
}

static void multiboot_layout_checks(UINT32 w, UINT32 h)
{
    const char *debian = "title Debian\nsort-key debian\narchitecture aa64\nlinux /EFI/Debian/linux\n";
    SHENG_UI_STATE ui = {0};
    SHENG_BLS_CATALOG cat;
    SHENG_BLS_ENTRY entries[7];
    SHENG_BLS_DISCOVERY additional = {entries, 7, 1};
    assert(sheng_bls_parse_entry_buf(&entries[0], "debian-13.conf", debian, strlen(debian)));
    sample_catalog(&cat, 0);
    sheng_ui_compute_layout(&ui, w, h);
    sheng_ui_set_systems(&ui, &cat, &additional);
    sheng_ui_build_cards(&ui, &cat);
    assert(ui.system_count == 2 && ui.card_count == 6);
    assert(ui.cards[0].action == SHENG_CARD_BOOT_LINUX_ENTRY);
    assert(ui.cards[1].action == SHENG_CARD_BOOT_ANDROID_A);
    assert(ui.cards[2].action == SHENG_CARD_OPEN_CONFIRM);

    assert(sheng_bls_parse_entry_buf(&entries[1], "debian-12.conf", debian, strlen(debian)));
    for (UINT32 i = 2; i < additional.capacity; i++) {
        char id[16];
        snprintf(id, sizeof(id), "extra-%u.conf", i);
        const char *content = "title Extra Linux\narchitecture aa64\nlinux /EFI/Extra/linux\n";
        assert(sheng_bls_parse_entry_buf(&entries[i], id, content, strlen(content)));
    }
    additional.count = additional.capacity;
    sample_catalog(&cat, 2);
    sheng_ui_set_systems(&ui, &cat, &additional);
    assert(ui.system_count == 8 && ui.system_pages > 1);
    assert(ui.boot_systems[1].count == 2);
    for (UINT32 page = 0; page < ui.system_pages; page++) {
        ui.system_page = page;
        sheng_ui_build_cards(&ui, &cat);
        for (UINT32 i = 0; i < ui.card_count; i++) {
            SHENG_RECT r = ui.card_rects[i];
            assert(sheng_ui_hit_test(&ui, r.x+r.w/2, r.y+r.h/2) == (INTN)i);
        }
    }
    ui.view = SHENG_VIEW_GENERATIONS;
    ui.versions_system = 1;
    sheng_ui_build_cards(&ui, &cat);
    assert(ui.gen_total_pages == 1 && ui.cards[1].action == SHENG_CARD_BOOT_VERSION);
    assert(ui.cards[2].action == SHENG_CARD_BACK_TO_MAIN);

    sample_catalog(&cat, 0);
    cat.android_a_configured = FALSE;
    sheng_ui_set_systems(&ui, &cat, NULL);
    ui.view = SHENG_VIEW_MAIN;
    sheng_ui_build_cards(&ui, &cat);
    assert(ui.system_count == 0 && ui.card_count == 4 && ui.cards[0].action == SHENG_CARD_OPEN_CONFIRM);
}

/* 每个系统恰好出现一次，翻页箭头只在可用时参与焦点遍历。 */
static void balanced_pages(void)
{
    SHENG_UI_STATE ui = {0};
    SHENG_BLS_CATALOG cat;
    sheng_bls_catalog_init(&cat);
    sheng_ui_compute_layout(&ui, 3048, 2032);
    for (UINT32 n = 1; n <= SHENG_BLS_MAX_ENTRIES+3; n++) {
        ui.system_count = n;
        ui.system_pages = n <= 6 ? 1 : (n+4)/5;
        UINT32 seen = 0;
        for (UINT32 page = 0; page < ui.system_pages; page++) {
            ui.system_page = page;
            sheng_ui_build_cards(&ui,&cat);
            UINT32 size = n/ui.system_pages + (page < n%ui.system_pages);
            assert(ui.card_count == size+4+(page>0)+(page+1<ui.system_pages));
            assert(ui.card_count <= SHENG_UI_MAX_CARDS);
            for (UINT32 i = 0; i < size; i++) {
                assert(ui.cards[i].entry_idx == (INT32)seen);
                seen++;
            }
        }
        assert(seen == n);
    }
}

static EFI_STATUS blt(EFI_GRAPHICS_OUTPUT_PROTOCOL *g, SHENG_COLOR *px, UINT32 op,
                      UINTN sx, UINTN sy, UINTN x, UINTN y, UINTN w, UINTN h, UINTN stride)
{
    (void)g; (void)px; (void)sx; (void)sy; (void)stride;
    assert(x+w <= info.HorizontalResolution && y+h <= info.VerticalResolution);
    if (op == EfiBltVideoFill && w == info.HorizontalResolution && h == info.VerticalResolution) full_frames++;
    blits++;
    return EFI_SUCCESS;
}

static EFI_GRAPHICS_OUTPUT_PROTOCOL gop = {.Mode=&mode, .Blt=blt};

static EFI_STATUS locate(const EFI_GUID *guid, void *unused, void **out)
{
    (void)unused;
    if (memcmp(guid, &EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID, sizeof(*guid))) {
        return EFI_NOT_FOUND;
    }
    *out = &gop;
    return EFI_SUCCESS;
}

static EFI_STATUS handle(EFI_HANDLE h, const EFI_GUID *guid, void **out)
{
    static UINT8 path_end[] = {0x7f, 0xff, 4, 0};
    if (h == image.DeviceHandle && !memcmp(guid, &EFI_DEVICE_PATH_PROTOCOL_GUID, sizeof(*guid))) {
        *out = path_end;
        return EFI_SUCCESS;
    }
    if (memcmp(guid, &EFI_LOADED_IMAGE_PROTOCOL_GUID, sizeof(*guid))) return EFI_NOT_FOUND;
    *out = &image;
    return EFI_SUCCESS;
}

static EFI_STATUS alloc(UINT32 pool, UINTN bytes, void **out)
{
    (void)pool;
    *out = malloc(bytes);
    return *out ? EFI_SUCCESS : EFI_OUT_OF_RESOURCES;
}

static EFI_STATUS release(void *p)
{
    free(p);
    return EFI_SUCCESS;
}

static EFI_STATUS load(BOOLEAN policy, EFI_HANDLE parent, void *dp, void *buf, UINTN n, EFI_HANDLE *child)
{
    (void)policy; (void)parent; (void)dp; (void)buf; (void)n;
    *child = &image;
    return EFI_SUCCESS;
}

static EFI_STATUS start(EFI_HANDLE h, UINTN *size, CHAR16 **data)
{
    (void)h; (void)size; (void)data;
    assert(menu_suppressed || inherited_timeout);
    quiet_handoffs++;
    return EFI_NOT_FOUND;
}

static EFI_STATUS get_var(CHAR16 *name, const EFI_GUID *guid, UINT32 *attr, UINTN *n, VOID *data)
{
    if (name[0] == 'S' && reset_modes) {
        assert(!memcmp(name,L"ShengResetModes",sizeof(L"ShengResetModes")));
        assert(!memcmp(guid,&SHENG_VENDOR_GUID,sizeof(*guid)) && *n == 1);
        *attr = EFI_VARIABLE_BOOTSERVICE_ACCESS;
        *(UINT8 *)data = reset_modes;
        return EFI_SUCCESS;
    }
    if (inherited_timeout && name[0] == 'L' && name[6] == 'C')
        return EFI_BUFFER_TOO_SMALL;
    return EFI_NOT_FOUND;
}

static EFI_STATUS set_var(CHAR16 *name, const EFI_GUID *guid, UINT32 attr, UINTN n, const void *data)
{
    if (name[0] == 'L' && name[6] == 'C') {
        assert(!inherited_timeout);
        if (EFI_ERROR(timeout_status)) { assert(n); return timeout_status; }
        assert(!memcmp(name, L"LoaderConfigTimeout", sizeof(L"LoaderConfigTimeout")));
        if (n) {
            assert(n == sizeof(L"menu-disabled") && !memcmp(data, L"menu-disabled", n));
        }
        menu_suppressed = n != 0;
        return EFI_SUCCESS;
    }
    if (!n) {
        if (name[0] == 'L') { loader_clears++; return entry_clear_status; }
        return EFI_SUCCESS;
    }
    if (name[0] == 'L') {
        if (EFI_ERROR(entry_write_status)) return entry_write_status;
        const CHAR16 *value = data;
        UINTN i = 0;
        while (i < n/2 && i+1 < sizeof(last_target) && value[i]) {
            last_target[i] = (char)value[i];
            i++;
        }
        last_target[i] = '\0';
    } else {
        assert(!memcmp(name,L"ShengOneShotTarget",sizeof(L"ShengOneShotTarget")));
        assert(!memcmp(guid,&SHENG_VENDOR_GUID,sizeof(*guid)));
        assert(attr == EFI_VARIABLE_BOOTSERVICE_ACCESS);
        if (reject_mode && n == 8) return EFI_WRITE_PROTECTED;
        assert(n < sizeof(last_target));
        memcpy(last_target, data, n);
        last_target[n] = '\0';
    }
    return EFI_SUCCESS;
}

static void reset(EFI_RESET_TYPE type, EFI_STATUS status, UINTN n, void *data)
{
    (void)status; (void)n; (void)data;
    last_reset = type;
    resets++;
}

typedef enum { INITIAL, TICK, FRAME, DOWN, UP, CONFIRM, BACK, PRESS, DRAG, LIFT,
               PRESSED, FOCUS, PAGE, ERROR_SHOWN, DELEGATED, DEFAULT_SENT, ENTRY_SENT, NO_HANDOFF, END } TEST_EVENT;
typedef struct {
    TEST_EVENT event;
    SHENG_UI_VIEW view;
    int index;
} STEP;
static const STEP *script;
static UINT32 step;
#define BY_ACTION 100
#define MAIN SHENG_VIEW_MAIN
#define GEN SHENG_VIEW_GENERATIONS
#define ASK SHENG_VIEW_CONFIRM

/* 负索引为空白。每个断言读取真实 efi_main 处理完上一个事件后的状态。 */
static const STEP touch_flow[] = {
    {INITIAL,MAIN,0}, {PRESS,MAIN,-1}, {DRAG,MAIN,1}, {LIFT,MAIN,1}, {TICK,MAIN,3},
    {PRESS,MAIN,0}, {PRESSED,MAIN,0}, {FRAME,MAIN,0}, {FRAME,MAIN,1}, {FRAME,MAIN,2},
    {DRAG,MAIN,1}, {PRESSED,MAIN,-1}, {LIFT,MAIN,1},
    {NO_HANDOFF,MAIN,0}, {PRESS,MAIN,0}, {LIFT,MAIN,-1}, {NO_HANDOFF,MAIN,0},
    {PRESS,MAIN,0}, {LIFT,MAIN,0}, {PAGE,GEN,0},
    {PRESS,GEN,0}, {LIFT,GEN,0}, {DEFAULT_SENT,GEN,0},
    {PRESS,GEN,6}, {LIFT,GEN,6}, {PAGE,GEN,1},
    {PRESS,GEN,3}, {PRESSED,GEN,3}, {LIFT,GEN,3}, {ENTRY_SENT,GEN,0},
    {PRESS,GEN,5}, {LIFT,GEN,5}, {PRESS,MAIN,4}, {LIFT,MAIN,4},
    {PRESS,ASK,1}, {LIFT,ASK,1}, {ERROR_SHOWN,ASK,0}, {PRESS,ASK,0}, {LIFT,ASK,0},
    {PRESS,MAIN,1}, {PRESSED,MAIN,1}, {LIFT,MAIN,1}, {END,MAIN,0}
};
static const STEP keys_flow[] = {
    {INITIAL,MAIN,0}, {DOWN,MAIN,0}, {FOCUS,MAIN,1}, {PRESS,MAIN,2}, {PRESSED,MAIN,2},
    {FOCUS,MAIN,1}, {DRAG,MAIN,-1}, {LIFT,MAIN,-1}, {FOCUS,MAIN,1},
    {PRESS,MAIN,0}, {DOWN,MAIN,1}, {PRESSED,MAIN,-1}, {LIFT,MAIN,0}, {NO_HANDOFF,MAIN,0},
    {CONFIRM,MAIN,2}, {FOCUS,ASK,0}, {CONFIRM,ASK,0}, {FOCUS,MAIN,2},
    {DOWN,MAIN,2}, {CONFIRM,MAIN,3}, {BACK,ASK,0}, {FOCUS,MAIN,3},
    {DOWN,MAIN,3}, {DOWN,MAIN,4}, {CONFIRM,MAIN,5}, {FOCUS,ASK,0},
    {DOWN,ASK,0}, {CONFIRM,ASK,1}, {FOCUS,ASK,0}, {BACK,ASK,0},
    {PRESS,MAIN,1}, {LIFT,MAIN,1}, {END,MAIN,0}
};
static const STEP timeout_flow[] = {
    {INITIAL,MAIN,0}, {TICK,MAIN,3}, {PRESS,MAIN,-1}, {LIFT,MAIN,-1}, {TICK,MAIN,2},
    {TICK,MAIN,1}, {DEFAULT_SENT,MAIN,0}, {UP,MAIN,0}, {CONFIRM,MAIN,5},
    {CONFIRM,ASK,0}, {PRESS,MAIN,1}, {LIFT,MAIN,1}, {END,MAIN,0}
};

SHENG_WAIT_RESULT __wrap_sheng_input_wait_ex(SHENG_INPUT_CONTEXT *ctx, UINT64 wait, SHENG_INPUT_EVENT *ev)
{
    memset(ev, 0, sizeof(*ev));
    for (;;) {
        STEP s = script[step++];
        assert(s.view == menu->view);
        BOOLEAN animating = menu->pressed_card >= 0 && menu->press_frame < SHENG_UI_TOUCH_LAST_FRAME;
        assert(wait == (animating ? 24U : menu->countdown_active ? 1000U : 250U));
        if (s.index >= BY_ACTION) {
            SHENG_CARD_ACTION wanted = (SHENG_CARD_ACTION)(s.index-BY_ACTION);
            s.index = -1;
            for (UINT32 i = 0; i < menu->card_count; i++) {
                if (menu->cards[i].action == wanted) s.index = (int)i;
            }
            assert(s.index >= 0);
        }
        switch (s.event) {
        case PAGE: {
            assert(menu->gen_page == (UINT32)s.index);
            unsigned prev = 0, next = 0, rows = 0;
            for (UINT32 i = 0; i < menu->card_count; i++) {
                prev += menu->cards[i].action == SHENG_CARD_PREV_GEN_PAGE;
                next += menu->cards[i].action == SHENG_CARD_NEXT_GEN_PAGE;
                rows += menu->cards[i].action == SHENG_CARD_BOOT_VERSION;
            }
            UINT32 rest = fixture_count-1-menu->gen_page*SHENG_UI_GEN_PER_PAGE;
            assert(rows == 1+(rest < 4 ? rest : 4));
            assert(prev == (menu->gen_page > 0) && next == (menu->gen_page+1 < menu->gen_total_pages));
            continue;
        }
        case INITIAL:
            assert(menu->selected == 0 && menu->countdown_secs == 3 && menu->pressed_card == -1);
            assert(!menu->keyboard_focus);
            blits = 0;
            continue;
        case TICK:
            assert(menu->countdown_active && menu->countdown_secs == (UINT32)s.index);
            if (ticks) assert(blits == 1);
            ticks++;
            blits = 0;
            return SHENG_WAIT_TIMEOUT;
        case FRAME:
            assert(animating && menu->press_frame == (UINT32)s.index);
            return SHENG_WAIT_TIMEOUT;
        case FOCUS: assert(menu->keyboard_focus && menu->selected == (UINT32)s.index); continue;
        case PRESSED: assert(menu->pressed_card == s.index); continue;
        case ERROR_SHOWN: assert(menu->status_is_error && menu->status_msg[0] && (resets || !last_target[0])); continue;
        case NO_HANDOFF: assert(!last_target[0] && full_frames == 1); continue;
        case DELEGATED: assert(loader_clears >= (unsigned)s.index && !last_target[0]);
            assert(quiet_handoffs && !menu_suppressed); continue;
        case DEFAULT_SENT: assert(!strcmp(last_target,"generation-6.conf"));
            assert(quiet_handoffs && !menu_suppressed); continue;
        case ENTRY_SENT: assert(!strcmp(last_target,"generation-7.conf"));
            assert(quiet_handoffs && !menu_suppressed); continue;
        case DOWN: case UP: case CONFIRM: case BACK:
            assert(menu->selected == (UINT32)s.index);
            ev->type = SHENG_INPUT_KEY;
            ev->action = s.event == DOWN ? SHENG_ACTION_DOWN : s.event == UP ? SHENG_ACTION_UP :
                         s.event == CONFIRM ? SHENG_ACTION_CONFIRM : SHENG_ACTION_BACK;
            return SHENG_WAIT_EVENT;
        case PRESS: case DRAG: case LIFT: {
            ev->type = s.event == PRESS ? SHENG_INPUT_TOUCH_DOWN :
                       s.event == DRAG ? SHENG_INPUT_TOUCH_MOVE : SHENG_INPUT_TOUCH_UP;
            ev->touch_mapped = TRUE;
            ev->touch_x = ev->touch_y = 0;
            if (s.index >= 0) {
                assert((UINT32)s.index < menu->card_count);
                SHENG_RECT r = menu->card_rects[s.index];
                ev->touch_x = r.x+r.w/2;
                ev->touch_y = r.y+r.h/2;
            }
            if (!ctx->accept_event(ctx->accept_context, ev)) continue;
            return SHENG_WAIT_EVENT;
        }
        case END: abort();
        }
    }
}

static void exercise(const STEP *steps, const char *target, unsigned expected_resets)
{
    EFI_BOOT_SERVICES bs = {.HandleProtocol=handle, .LocateProtocol=locate, .AllocatePool=alloc,
                            .FreePool=release, .LoadImage=load, .StartImage=start};
    EFI_RUNTIME_SERVICES rt = {.ResetSystem=reset, .GetVariable=get_var, .SetVariable=set_var};
    EFI_SYSTEM_TABLE st = {.BootServices=&bs, .RuntimeServices=&rt};
    image.DeviceHandle = &image;
    full_frames = blits = resets = ticks = step = loader_clears = 0;
    quiet_handoffs = 0;
    menu_suppressed = FALSE;
    last_target[0] = '\0';
    script = steps;
    assert(efi_main(&image, &st) == EFI_SUCCESS);
    assert(script[step].event == END && !strcmp(last_target, target) && resets == expected_resets);
}

/* 覆盖首尾页、端点焦点和返回后的导航。 */
static void pagination(UINT32 count)
{
    STEP steps[200];
    unsigned n = 0;
    fixture_count = count;
    const int prev = BY_ACTION+SHENG_CARD_PREV_GEN_PAGE;
    const int next = BY_ACTION+SHENG_CARD_NEXT_GEN_PAGE;
    const int back = BY_ACTION+SHENG_CARD_BACK_TO_MAIN;
    const UINT32 pages = (count+2)/4;
    steps[n++] = (STEP){PRESS,MAIN,0};
    steps[n++] = (STEP){LIFT,MAIN,0};
    steps[n++] = (STEP){PAGE,GEN,0};
    for (UINT32 p = 1; p < pages; p++) {
        steps[n++] = (STEP){PRESS,GEN,next};
        steps[n++] = (STEP){LIFT,GEN,next};
        steps[n++] = (STEP){PAGE,GEN,(int)p};
    }
    for (UINT32 p = pages-1; p > 0; p--) {
        steps[n++] = (STEP){CONFIRM,GEN,prev};
        steps[n++] = (STEP){PAGE,GEN,(int)p-1};
    }
    steps[n++] = (STEP){PRESS,GEN,back};
    steps[n++] = (STEP){LIFT,GEN,back};
    steps[n++] = (STEP){PRESS,MAIN,0};
    steps[n++] = (STEP){LIFT,MAIN,0};
    steps[n++] = (STEP){PAGE,GEN,0};
    steps[n++] = (STEP){BACK,GEN,0};
    steps[n++] = (STEP){PRESS,MAIN,1};
    steps[n++] = (STEP){LIFT,MAIN,1};
    steps[n++] = (STEP){END,MAIN,0};
    exercise(steps, "android-a", 0);
}

/* 空白手势唤醒 WaitForInput 多次，实际 wait_ex 必须等到同一只 timer 到期。 */
extern SHENG_WAIT_RESULT __real_sheng_input_wait_ex(SHENG_INPUT_CONTEXT *, UINT64, SHENG_INPUT_EVENT *);
static unsigned timers, waits, ignored, closed, stalls;

static EFI_STATUS create_timer(UINT32 type, EFI_TPL tpl, void (*notify)(EFI_EVENT, void *),
                               void *arg, EFI_EVENT *event)
{
    (void)tpl; (void)notify; (void)arg;
    assert(type == EVT_TIMER);
    *event = &timers;
    timers++;
    return EFI_SUCCESS;
}

static EFI_STATUS arm_timer(EFI_EVENT event, EFI_TIMER_DELAY delay, UINT64 duration)
{
    assert(event == &timers);
    assert(delay == TimerCancel || (delay == TimerRelative && duration == 10000000));
    return EFI_SUCCESS;
}

static EFI_STATUS close_timer(EFI_EVENT event)
{
    assert(event == &timers);
    closed++;
    return EFI_SUCCESS;
}

static EFI_STATUS bad_wait(UINTN count, EFI_EVENT *events, UINTN *index)
{
    (void)index;
    assert(count == 1 && events[0] == &timers);
    return EFI_DEVICE_ERROR;
}

static EFI_STATUS stall(UINTN us)
{
    assert(us == 10000);
    stalls++;
    return EFI_SUCCESS;
}

static EFI_STATUS wake(UINTN count, EFI_EVENT *events, UINTN *index)
{
    assert(count == 2 && events[0] == &timers && events[1] == &waits);
    *index = ++waits > 3 ? 0 : 1;
    return EFI_SUCCESS;
}

static EFI_STATUS read_touch(EFI_ABSOLUTE_POINTER_PROTOCOL *touch, EFI_ABSOLUTE_POINTER_STATE *state)
{
    (void)touch;
    if (!waits || waits > 3) return EFI_NOT_READY;
    *state = (EFI_ABSOLUTE_POINTER_STATE){.CurrentX=waits, .CurrentY=1, .ActiveButtons=waits < 3};
    return EFI_SUCCESS;
}

static BOOLEAN reject_blank(void *context, const SHENG_INPUT_EVENT *ev)
{
    assert(ev->touch_mapped && sheng_ui_hit_test(context, ev->touch_x, ev->touch_y) == -1);
    ignored++;
    return FALSE;
}

static void blank_deadline(void)
{
    SHENG_UI_STATE ui = {0};
    SHENG_BLS_CATALOG cat;
    sample_catalog(&cat, 0);
    sheng_ui_compute_layout(&ui, 1000, 666);
    sheng_ui_build_cards(&ui, &cat);
    EFI_BOOT_SERVICES bs = {.CreateEvent=create_timer, .SetTimer=arm_timer,
                            .CloseEvent=close_timer, .WaitForEvent=wake};
    EFI_ABSOLUTE_POINTER_MODE bounds = {.AbsoluteMaxX=999, .AbsoluteMaxY=665};
    EFI_ABSOLUTE_POINTER_PROTOCOL touch = {.GetState=read_touch, .WaitForInput=&waits, .Mode=&bounds};
    SHENG_INPUT_CONTEXT input = {.bs=&bs, .touch=&touch, .screen_w=1000, .screen_h=666,
                                 .accept_event=reject_blank, .accept_context=&ui};
    SHENG_INPUT_EVENT event;
    assert(__real_sheng_input_wait_ex(&input, 1000, &event) == SHENG_WAIT_TIMEOUT);
    assert(timers == 1 && closed == 1 && waits == 4 && ignored == 3 && stalls == 0);

    input.touch = NULL;
    bs.WaitForEvent = bad_wait;
    bs.Stall = stall;
    assert(__real_sheng_input_wait_ex(&input, 1000, &event) == SHENG_WAIT_TIMEOUT);
    assert(timers == 2 && closed == 2 && stalls == 100);
}

int main(void)
{
    const UINT32 sizes[][2] = {{360,640}, {640,360}, {800,600}, {1280,720}, {3048,2032}};
    for (UINT32 i = 0; i < sizeof(sizes)/sizeof(sizes[0]); i++) {
        layout_checks(sizes[i][0],sizes[i][1]);
        multiboot_layout_checks(sizes[i][0],sizes[i][1]);
    }
    balanced_pages();
    blank_deadline();
    exercise(touch_flow, "android-a", 1);
    assert(last_reset == EfiResetCold);
    exercise(keys_flow, "android-a", 1);
    assert(last_reset == EfiResetShutdown);
    exercise(timeout_flow, "android-a", 0);
    for (int i = 0; i < 2; i++) {
        const STEP unavailable[] = {
            {PRESS,MAIN,2+i}, {LIFT,MAIN,2+i}, {PRESS,ASK,1}, {LIFT,ASK,1},
            {ERROR_SHOWN,ASK,0}, {BACK,ASK,0}, {PRESS,MAIN,1}, {LIFT,MAIN,1}, {END,MAIN,0}
        };
        const STEP handoff[] = {
            {PRESS,MAIN,2+i}, {LIFT,MAIN,2+i}, {PRESS,ASK,1}, {LIFT,ASK,1}, {END,ASK,0}
        };
        reset_modes = 1U << (1-i);
        exercise(unavailable, "android-a", 0);
        reset_modes = 1U << i;
        exercise(handoff, i ? "recovery" : "fastboot", 0);
        reject_mode = TRUE;
        exercise(unavailable, "android-a", 0);
        reject_mode = FALSE;
        reset_modes = 0;
    }
    const UINT32 counts[] = {1,5,6,9,48};
    for (UINT32 i = 0; i < sizeof(counts)/sizeof(counts[0]); i++)
        if (counts[i] > 1) pagination(counts[i]);
    fixture_count = 1;
    const STEP rejected[] = {
        {PRESS,MAIN,0}, {LIFT,MAIN,0}, {PRESS,MAIN,1}, {LIFT,MAIN,1}, {END,MAIN,0}
    };
    entry_write_status = EFI_WRITE_PROTECTED;
    exercise(rejected, "android-a", 0);
    assert(!quiet_handoffs);
    entry_write_status = EFI_SUCCESS;
    inherited_timeout = TRUE;
    exercise(rejected, "android-a", 0);
    assert(quiet_handoffs == 1);
    inherited_timeout = FALSE;
    timeout_status = EFI_WRITE_PROTECTED;
    exercise(rejected, "android-a", 0);
    assert(!quiet_handoffs);
    timeout_status = EFI_SUCCESS;
    entry_clear_status = EFI_WRITE_PROTECTED;
    exercise(rejected, "android-a", 0);
    assert(!quiet_handoffs);
    partial_catalog = TRUE;
    exercise(rejected, "android-a", 0);
    assert(loader_clears == 1 && !quiet_handoffs);
    entry_clear_status = EFI_NOT_FOUND;
    const STEP fallback[] = {
        {TICK,MAIN,3}, {TICK,MAIN,2}, {TICK,MAIN,1}, {DELEGATED,MAIN,2},
        {PRESS,MAIN,0}, {LIFT,MAIN,0}, {DELEGATED,MAIN,4},
        {PRESS,MAIN,3}, {LIFT,MAIN,3},
        {BACK,ASK,0}, {PRESS,MAIN,1}, {LIFT,MAIN,1}, {END,MAIN,0}
    };
    exercise(fallback, "android-a", 0);
    puts("Passed boot menu input, handoff selection, paging and hit geometry checks");
    return 0;
}
