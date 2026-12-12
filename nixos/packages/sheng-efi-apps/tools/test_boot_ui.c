/* 主机回归：运行实际 efi_main，用内存服务代替 GOP、ESP、计时器与重启。 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sheng_ui.h"

extern EFI_STATUS efi_main(EFI_HANDLE, EFI_SYSTEM_TABLE *);
extern void __real_sheng_ui_build_cards(SHENG_UI_STATE *, const SHENG_BLS_CATALOG *);

static SHENG_UI_STATE *menu;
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
    cat->nixos_count = count;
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

EFI_STATUS __wrap_sheng_bls_load_from_esp(EFI_BOOT_SERVICES *bs, EFI_HANDLE device, SHENG_BLS_CATALOG *cat)
{
    (void)bs; (void)device;
    sample_catalog(cat, 9);
    return EFI_SUCCESS;
}

static void layout_checks(UINT32 w, UINT32 h)
{
    SHENG_UI_STATE ui = {0};
    SHENG_BLS_CATALOG cat;
    sheng_ui_compute_layout(&ui, w, h);
    UINT32 capacity = sheng_ui_required_scratch_pixels(&ui);
    for (UINT32 count = 0; count <= SHENG_BLS_MAX_ENTRIES; count++) {
        sample_catalog(&cat, count);
        ui.view = SHENG_VIEW_GENERATIONS;
        ui.gen_page = 0;
        sheng_ui_build_cards(&ui, &cat);
        for (UINT32 p = 0; p < ui.gen_total_pages; p++) {
            ui.gen_page = p;
            sheng_ui_build_cards(&ui, &cat);
            assert(ui.card_count && ui.card_count <= SHENG_UI_MAX_CARDS);
            assert(ui.cards[ui.card_count-1].action == SHENG_CARD_BACK_TO_MAIN);
            if (count) {
                assert(ui.cards[0].action == SHENG_CARD_BOOT_NIXOS_ENTRY);
                assert(ui.cards[0].entry_idx == (INT32)(p*ui.per_page));
            }
            for (UINT32 i = 0; i < ui.card_count; i++) {
                SHENG_RECT r = ui.card_rects[i];
                assert(r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0);
                assert(r.x+r.w <= (INT32)w && r.y+r.h <= (INT32)h);
                assert((UINT32)(r.w*r.h) <= capacity);
                for (UINT32 j = 0; j < i; j++) {
                    SHENG_RECT b = ui.card_rects[j];
                    assert(r.x >= b.x+b.w || b.x >= r.x+r.w || r.y >= b.y+b.h || b.y >= r.y+r.h);
                }
                assert(sheng_input_hit_test(ui.card_rects, ui.card_count, r.x+r.w/2, r.y+r.h/2) == (INTN)i);
            }
        }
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
    assert(!memcmp(guid, &EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID, sizeof(*guid)));
    *out = &gop;
    return EFI_SUCCESS;
}

static EFI_STATUS handle(EFI_HANDLE h, const EFI_GUID *guid, void **out)
{
    (void)h;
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
    (void)policy; (void)parent; (void)dp; (void)buf; (void)n; (void)child;
    return EFI_NOT_FOUND;
}

static EFI_STATUS start(EFI_HANDLE h, UINTN *size, CHAR16 **data)
{
    (void)h; (void)size; (void)data;
    return EFI_NOT_FOUND;
}

static EFI_STATUS set_var(CHAR16 *name, const EFI_GUID *guid, UINT32 attr, UINTN n, const void *data)
{
    (void)guid; (void)attr;
    if (!n) return EFI_SUCCESS;
    if (name[0] == 'L') {
        const CHAR16 *value = data;
        UINTN i = 0;
        while (i < n/2 && i+1 < sizeof(last_target) && value[i]) {
            last_target[i] = (char)value[i];
            i++;
        }
        last_target[i] = '\0';
    } else {
        assert(n < sizeof(last_target));
        memcpy(last_target, data, n);
        last_target[n] = '\0';
    }
    return EFI_SUCCESS;
}

static void reset(EFI_RESET_TYPE type, EFI_STATUS status, UINTN n, void *data)
{
    (void)status; (void)n; (void)data;
    assert(type == EfiResetCold);
    resets++;
}

typedef enum { INITIAL, TICK, EXPIRE, DOWN, UP, CONFIRM, BACK, PRESS, DRAG, LIFT, CHECK, END } TEST_EVENT;
typedef struct {
    TEST_EVENT event;
    SHENG_UI_VIEW view;
    int index;
} STEP;
static const STEP *script;
static UINT32 step;
#define MAIN SHENG_VIEW_MAIN
#define GEN SHENG_VIEW_GENERATIONS
#define TOOLS SHENG_VIEW_TOOLS

/* 每一步在上一步经过实际事件循环后执行。CHECK 检查已选系统或世代。 */
static const STEP flow[] = {
    {INITIAL, MAIN, 0}, {TICK, MAIN, 0}, {PRESS, MAIN, 1}, {DRAG, MAIN, 2}, {LIFT, MAIN, 2},
    {CHECK, MAIN, 0}, {PRESS, MAIN, 1}, {LIFT, MAIN, 1}, {CHECK, MAIN, 1},
    {DOWN, MAIN, 0}, {CONFIRM, MAIN, 1}, {CHECK, MAIN, 0},
    {DOWN, MAIN, 0}, {CONFIRM, MAIN, 1}, {CHECK, MAIN, 1},
    {PRESS, MAIN, 2}, {LIFT, MAIN, 2}, {CHECK, GEN, 6},
    {PRESS, GEN, 3}, {LIFT, GEN, 3}, {CHECK, GEN, 7}, {CONFIRM, GEN, 0},
    {PRESS, GEN, 5}, {LIFT, GEN, 5}, {CHECK, GEN, 0}, {BACK, GEN, 0},
    {DOWN, MAIN, 2}, {CONFIRM, MAIN, 3}, {DOWN, TOOLS, 0}, {CONFIRM, TOOLS, 1},
    {BACK, TOOLS, 1}, {DOWN, MAIN, 3}, {CONFIRM, MAIN, 0}, {END, MAIN, 0},
};
static const STEP timeout_flow[] = {
    {INITIAL, MAIN, 0}, {TICK, MAIN, 0}, {TICK, MAIN, 0}, {EXPIRE, MAIN, 0},
    {UP, MAIN, 0}, {CONFIRM, MAIN, 3}, {CONFIRM, TOOLS, 0}, {END, TOOLS, 0},
};

SHENG_WAIT_RESULT __wrap_sheng_input_wait_ex(SHENG_INPUT_CONTEXT *ctx, UINT64 wait, SHENG_INPUT_EVENT *ev)
{
    (void)ctx;
    memset(ev, 0, sizeof(*ev));
    for (;;) {
        STEP s = script[step++];
        assert(s.view == menu->view);
        assert(wait == (menu->countdown_active ? 1000U : 250U));
        switch (s.event) {
        case INITIAL:
            assert(menu->selected == 0 && menu->countdown_secs == 3);
            blits = 0;
            continue;
        case TICK:
        case EXPIRE:
            if (ticks) assert(blits == 1);
            ticks++;
            blits = 0;
            return SHENG_WAIT_TIMEOUT;
        case CHECK:
            assert(!menu->pressed);
            if (s.view == MAIN) assert(menu->android == (BOOLEAN)s.index && full_frames == 1);
            else assert(menu->gen_entry == (UINT32)s.index && menu->selected == 0);
            if (s.view == GEN && s.index == 0) assert(!strcmp(last_target, "generation-7.conf"));
            continue;
        case DOWN: case UP: case CONFIRM: case BACK:
            assert(menu->selected == (UINT32)s.index);
            if (s.event == UP && script == timeout_flow) assert(!strcmp(last_target, "generation-6.conf"));
            ev->type = SHENG_INPUT_KEY;
            ev->action = s.event == DOWN ? SHENG_ACTION_DOWN : s.event == UP ? SHENG_ACTION_UP :
                         s.event == CONFIRM ? SHENG_ACTION_CONFIRM : SHENG_ACTION_BACK;
            return SHENG_WAIT_EVENT;
        case PRESS: case DRAG: case LIFT: {
            assert((UINT32)s.index < menu->card_count);
            const SHENG_RECT *r = &menu->card_rects[s.index];
            if (s.event == DRAG) assert(menu->pressed);
            ev->type = s.event == PRESS ? SHENG_INPUT_TOUCH_DOWN :
                       s.event == DRAG ? SHENG_INPUT_TOUCH_MOVE : SHENG_INPUT_TOUCH_UP;
            ev->touch_mapped = TRUE;
            ev->touch_x = r->x+r->w/2;
            ev->touch_y = r->y+r->h/2;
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
    EFI_RUNTIME_SERVICES rt = {.ResetSystem=reset, .SetVariable=set_var};
    EFI_SYSTEM_TABLE st = {.BootServices=&bs, .RuntimeServices=&rt};
    image.DeviceHandle = &image;
    full_frames = blits = resets = ticks = step = 0;
    last_target[0] = '\0';
    script = steps;
    assert(efi_main(&image, &st) == EFI_SUCCESS);
    assert(script[step].event == END && !strcmp(last_target, target) && resets == expected_resets);
}

int main(void)
{
    const UINT32 sizes[][2] = {{360,640}, {640,360}, {800,600}, {1280,720}, {3048,2032}};
    for (UINT32 i = 0; i < sizeof(sizes)/sizeof(sizes[0]); i++) layout_checks(sizes[i][0],sizes[i][1]);
    SHENG_UI_STATE ui = {0};
    SHENG_BLS_CATALOG cat;
    sample_catalog(&cat, 0);
    sheng_ui_compute_layout(&ui, 3048, 2032);
    ui.view = TOOLS;
    ui.nested_mode = TRUE;
    sheng_ui_build_cards(&ui, &cat);
    assert(ui.card_count == 2 && ui.cards[0].action == SHENG_CARD_REBOOT);
    exercise(flow, "android-a", 1);
    exercise(timeout_flow, "menu", 0);
    puts("Passed boot menu input, handoff selection, paging and hit geometry checks");
    return 0;
}
