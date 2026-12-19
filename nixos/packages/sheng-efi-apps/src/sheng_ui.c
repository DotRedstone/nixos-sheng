/* 同一套几何驱动 GOP 局部绘制、触摸命中和按键遍历。 */
#include "sheng_ui.h"

static VOID append(char *dst, UINTN cap, const char *src)
{
    UINTN n = 0;
    while (n + 1 < cap && dst[n]) n++;
    while (n + 1 < cap && *src) dst[n++] = *src++;
    dst[n] = '\0';
}

static VOID number(char *dst, UINTN cap, UINT64 value)
{
    char reverse[22];
    UINTN i = sizeof(reverse) - 1;
    reverse[i] = '\0';
    do {
        reverse[--i] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    append(dst, cap, reverse + i);
}

static UINT32 smaller(UINT32 a, UINT32 b)
{
    return a < b ? a : b;
}

/* 以端点换算尺寸；相邻热区在缩放取整后仍然相接。 */
static SHENG_RECT box(const SHENG_UI_STATE *ui, INT32 x, INT32 y, INT32 w, INT32 h)
{
    SHENG_RECT c = ui->canvas;
    INT32 left = x * c.w / 1000, top = y * c.h / 666;
    return (SHENG_RECT){c.x + left, c.y + top,
                        (x+w)*c.w/1000 - left, (y+h)*c.h/666 - top};
}

VOID sheng_ui_compute_layout(SHENG_UI_STATE *ui, UINT32 w, UINT32 h)
{
    ui->narrow = w < h;
    UINT32 cw = smaller(w, 3048);
    if (!ui->narrow) cw = smaller(cw, (UINT32)((UINT64)h*1000/666));
    UINT32 ch = smaller(h, ui->narrow ? cw*3/2 : cw*666/1000);
    ui->canvas = (SHENG_RECT){(INT32)(w-cw)/2, (INT32)(h-ch)/2, (INT32)cw, (INT32)ch};
    ui->display = cw >= 2400 ? SHENG_FONT_POSTER : cw >= 1600 ? SHENG_FONT_DISPLAY :
                  cw >= 950 ? SHENG_FONT_MEDIUM_DISPLAY : cw >= 650 ? SHENG_FONT_TITLE : SHENG_FONT_BODY;
    ui->heading = cw >= 2200 ? SHENG_FONT_MEDIUM_DISPLAY : cw >= 1400 ? SHENG_FONT_TITLE :
                  cw >= 700 ? SHENG_FONT_BODY : SHENG_FONT_COMPACT_TITLE;
    ui->body = cw >= 2200 ? SHENG_FONT_MEDIUM_DISPLAY : cw >= 1300 ? SHENG_FONT_TITLE :
               cw >= 800 ? SHENG_FONT_COMPACT_TITLE : SHENG_FONT_CAPTION;
    ui->small = cw >= 2200 ? SHENG_FONT_BODY : cw >= 1200 ? SHENG_FONT_COMPACT_TITLE : SHENG_FONT_MICRO;
    ui->per_page = (ui->narrow || cw < 700) ? 2 : cw < 1000 ? 3 : SHENG_UI_GEN_PER_PAGE;
    ui->systems = ui->narrow ? box(ui, 44, 81, 912, 402) : box(ui, 85, 105, 830, 365);
    ui->timer = ui->narrow ? box(ui, 125, 267, 260, 47) : box(ui, 245, 288, 145, 37);
    ui->footer = box(ui, 55, 585, 890, 78);
    ui->pressed_card = -1;
}

static VOID add(SHENG_UI_STATE *ui, SHENG_CARD_ACTION action, INT32 entry, SHENG_RECT bounds)
{
    UINT32 i = ui->card_count++;
    ui->cards[i] = (SHENG_UI_CARD){action, entry};
    ui->card_rects[i] = bounds;
}

VOID sheng_ui_set_systems(SHENG_UI_STATE *ui, const SHENG_BLS_CATALOG *cat,
                         const SHENG_BLS_DISCOVERY *discovery)
{
    ui->system_count = 0;
    ui->system_page = 0;
    ui->versions_system = 0;
    if (cat->nixos_count)
        ui->boot_systems[ui->system_count++] = (SHENG_UI_SYSTEM){
            "NixOS", SHENG_CARD_BOOT_DEFAULT_NIXOS, cat->nixos_entries,
            cat->nixos_count, cat->default_nixos_idx};
    /* 仅一级入口能把变量直接交还 U-Boot。缺探针时保留原有系统排序。 */
    BOOLEAN unixnu = cat->unixnu_present && !ui->nested_mode;
    const SHENG_UI_SYSTEM android = {"Android", SHENG_CARD_BOOT_ANDROID_A, NULL, 0, -1};
    if (unixnu) {
        if (cat->android_a_configured)
            ui->boot_systems[ui->system_count++] = android;
        ui->boot_systems[ui->system_count++] =
            (SHENG_UI_SYSTEM){cat->unixnu_ready ? "UniXNU" : "UniXNU (unavailable)",
                              SHENG_CARD_BOOT_UNIXNU, NULL, 0, -1};
    }
    if (discovery) {
        for (UINT32 i = 0; i < discovery->count;) {
            const SHENG_BLS_ENTRY *first = &discovery->entries[i++];
            UINT32 start = i-1;
            INT32 preferred = first->is_default ? 0 : -1;
            /* 发现目录已按系统 ID 排序。EFI-only 条目没有 Type #1 交接路径。 */
            while (i < discovery->count &&
                   sheng_bls_same_system(first, &discovery->entries[i]) &&
                   discovery->entries[i].is_linux == first->is_linux) {
                if (discovery->entries[i].is_default) preferred = (INT32)(i-start);
                i++;
            }
            if (first->is_linux)
                ui->boot_systems[ui->system_count++] = (SHENG_UI_SYSTEM){
                    first->title, SHENG_CARD_BOOT_LINUX_ENTRY, first, i-start, preferred};
        }
    }
    if (!unixnu && cat->android_a_configured)
        ui->boot_systems[ui->system_count++] = android;
    ui->curved_home = ui->system_count == 2;
    ui->system_pages = (ui->system_count+ui->per_page-1)/ui->per_page;
}

static VOID add_system(SHENG_UI_STATE *ui, UINT32 idx, SHENG_RECT bounds)
{
    const SHENG_UI_SYSTEM *system = &ui->boot_systems[idx];
    SHENG_CARD_ACTION action = system->action;
    if (system->count > 1 && (!ui->curved_home || action != SHENG_CARD_BOOT_DEFAULT_NIXOS))
        action = SHENG_CARD_OPEN_VERSIONS;
    add(ui, action, (INT32)idx, bounds);
}

VOID sheng_ui_build_cards(SHENG_UI_STATE *ui, const SHENG_BLS_CATALOG *cat)
{
    ui->card_count = 0;
    const SHENG_UI_SYSTEM *versions = &ui->boot_systems[ui->versions_system];
    ui->gen_total_pages = versions->count ? (versions->count+ui->per_page-1)/ui->per_page : 1;
    if (ui->gen_page >= ui->gen_total_pages) ui->gen_page = 0;
    INT32 x = ui->narrow ? 45 : 150, width = 1000-2*x;
    if (ui->view == SHENG_VIEW_MAIN && ui->curved_home) {
        /* 名称框是方向键焦点的位置，触控覆盖两片完整的色面。 */
        SHENG_RECT slots[] = {
            ui->narrow ? box(ui, 90, 190, 500, 79) : box(ui, 164, 210, 350, 80),
            ui->narrow ? box(ui, 404, 349, 500, 75) : box(ui, 530, 328, 332, 80)
        };
        add_system(ui, 0, slots[0]);
        add_system(ui, 1, slots[1]);
        ui->timer_on_curve = cat->default_nixos_idx >= 0;
        ui->timer = ui->timer_on_curve ?
            (ui->narrow ? box(ui, 125, 267, 260, 47) : box(ui, 245, 288, 145, 37)) :
            box(ui, 435, 23, 130, 63);
        BOOLEAN generations = cat->nixos_count > 1;
        if (generations)
            add(ui, SHENG_CARD_OPEN_VERSIONS, 0,
                ui->narrow ? box(ui, 62, 501, 515, 69) : box(ui, 277, 501, 266, 62));
        add(ui, SHENG_CARD_OPEN_TOOLS, -1,
            ui->narrow ? box(ui, generations ? 602 : 332, 501, 336, 69) :
                         box(ui, generations ? 556 : 416, 501, 167, 62));
    } else if (ui->view == SHENG_VIEW_MAIN) {
        ui->timer_on_curve = FALSE;
        ui->timer = box(ui, 500, 40, 130, 74);
        UINT32 first = ui->system_page*ui->per_page;
        UINT32 count = smaller(ui->system_count-first, ui->per_page);
        UINT32 rows = smaller(ui->system_count, ui->per_page);
        INT32 step = rows ? (INT32)smaller(110, 352/rows) : 0;
        INT32 top = 136+(352-(INT32)count*step)/2;
        for (UINT32 i = 0; i < count; i++)
            add_system(ui, first+i, box(ui, x, top+(INT32)i*step, width, step-11));
        INT32 pager_w = ui->narrow ? 159 : 96;
        if (ui->system_page > 0)
            add(ui, SHENG_CARD_PREV_SYSTEM_PAGE, -1, box(ui, x, 505, pager_w, 73));
        if (ui->system_page+1 < ui->system_pages)
            add(ui, SHENG_CARD_NEXT_SYSTEM_PAGE, -1,
                box(ui, x+pager_w+(ui->narrow ? 145 : 110), 505, pager_w, 73));
        add(ui, SHENG_CARD_OPEN_TOOLS, -1,
            box(ui, 1000-x-(ui->narrow ? 275 : 148), 40, ui->narrow ? 275 : 148, 74));
    } else {
        if (ui->view == SHENG_VIEW_GENERATIONS) {
            UINT32 first = ui->gen_page*ui->per_page;
            UINT32 count = smaller(versions->count-first, ui->per_page);
            if (ui->gen_entry < first || ui->gen_entry >= first+count) ui->gen_entry = first;
            if (count) add(ui, SHENG_CARD_BOOT_VERSION, (INT32)ui->gen_entry,
                           box(ui, 1000-x-(ui->narrow ? 360 : 190), 505, ui->narrow ? 360 : 190, 73));
            INT32 step = 352/(INT32)ui->per_page;
            for (UINT32 i = 0; i < count; i++) {
                add(ui, SHENG_CARD_SELECT_ENTRY, (INT32)(first+i),
                    box(ui, x, 136+(INT32)i*step, width, step-3));
            }
            INT32 pager_w = ui->narrow ? 159 : 96;
            if (ui->gen_page > 0)
                add(ui, SHENG_CARD_PREV_GEN_PAGE, -1, box(ui, x, 505, pager_w, 73));
            if (ui->gen_page+1 < ui->gen_total_pages)
                add(ui, SHENG_CARD_NEXT_GEN_PAGE, -1,
                    box(ui, x+pager_w+(ui->narrow ? 145 : 110), 505, pager_w, 73));
        } else {
            add(ui, SHENG_CARD_REBOOT, -1, box(ui, x, 145, width, 100));
        }
        add(ui, SHENG_CARD_BACK_TO_MAIN, -1, box(ui, 1000-x-(ui->narrow ? 275 : 148), 40,
                                                 ui->narrow ? 275 : 148, 74));
    }
    if (ui->selected >= ui->card_count) ui->selected = 0;
}

#define STRIP_HEIGHT 96

UINT32 sheng_ui_required_scratch_pixels(const SHENG_UI_STATE *ui)
{
    return (UINT32)ui->canvas.w * STRIP_HEIGHT;
}

static VOID text(SHENG_SURFACE *s, INT32 x, INT32 y, INT32 w, INT32 h,
                 const char *str, SHENG_FONT_ID font, SHENG_COLOR color)
{
    if (w > 0 && h > 0) {
        sheng_surf_draw_inter(s, x, sheng_font_cap_y(font, y, h), str, font, 0, color, w);
    }
}

static SHENG_FONT_ID fit(SHENG_FONT_ID wanted, const char *str, INT32 w, INT32 h)
{
    static const SHENG_FONT_ID sizes[] = {SHENG_FONT_POSTER, SHENG_FONT_DISPLAY,
        SHENG_FONT_MEDIUM_DISPLAY, SHENG_FONT_TITLE, SHENG_FONT_BODY, SHENG_FONT_LABEL,
        SHENG_FONT_COMPACT_TITLE, SHENG_FONT_CAPTION, SHENG_FONT_MICRO};
    for (UINT32 i = 0; i < sizeof(sizes)/sizeof(sizes[0]); i++) {
        SHENG_FONT_ID f = sizes[i];
        if (SHENG_FONT_BANKS[f].px_size <= SHENG_FONT_BANKS[wanted].px_size &&
            (INT32)sheng_font_measure(f, str, 0) <= w &&
            SHENG_FONT_BANKS[f].px_size <= h) return f;
    }
    return SHENG_FONT_MICRO;
}

static BOOLEAN begin(SHENG_GFX *g, SHENG_RECT r)
{
    return sheng_gfx_begin_region(g, (UINT32)r.w, (UINT32)r.h, MD_SURFACE);
}

static VOID commit(SHENG_GFX *g, SHENG_RECT r)
{
    sheng_gfx_commit_region(g, (UINT32)r.x, (UINT32)r.y);
}

static VOID glyph(SHENG_SURFACE *s, INT32 x, INT32 y, INT32 size, const UINT8 *mask,
                  SHENG_COLOR color)
{
    sheng_surf_alpha_mask_scaled(s, x, y, size, size, mask, SHENG_DOCK_ICON_SIZE,
                                 SHENG_DOCK_ICON_SIZE, color, 255);
}

/* 以同一逐行轮廓裁出两块可点表面。定点 smoothstep 在两端保持水平切线。 */
typedef struct { INT32 left, split, right, gap; } SYSTEM_SPAN;

/* 轮廓使用 1/256 像素，低斜率处也能连续过渡。 */
static INT32 arc_inset(INT32 row, INT32 radius)
{
    if (row >= radius) return 0;
    INT32 r = radius*256, y = r-row*256-128;
    INT64 square = (INT64)r*r-(INT64)y*y;
    INT32 lo = 0, hi = r;
    while (hi-lo > 1) {
        INT32 mid = (lo+hi)/2;
        if ((INT64)mid*mid <= square) lo = mid;
        else hi = mid;
    }
    return r-lo;
}

static SYSTEM_SPAN system_span(const SHENG_UI_STATE *ui, INT32 y)
{
    SHENG_RECT r = ui->systems;
    INT32 row = y-r.y, end = r.h-1-row;
    INT32 wide = r.h*36/100, small = r.h/12;
    INT32 left = arc_inset(row, wide) + arc_inset(end, small);
    INT32 right = arc_inset(row, small) + arc_inset(end, wide);
    INT64 t = ((INT64)row*2+1)*65536/(2*r.h);
    INT64 ease = ((t*t >> 16)*(196608-2*t)) >> 16;
    INT32 split = r.x*256 + (INT32)((INT64)r.w*(748*65536-475*ease)/256000);
    return (SYSTEM_SPAN){r.x*256+left, split, (r.x+r.w)*256-right, (1+r.w/420)*256};
}

static BOOLEAN inside(SHENG_RECT r, INT32 x, INT32 y)
{
    return x >= r.x && x < r.x+r.w && y >= r.y && y < r.y+r.h;
}

static INT32 button_radius(SHENG_RECT r)
{
    return (INT32)smaller((UINT32)r.h/3, (UINT32)r.w/4);
}

INTN sheng_ui_hit_test(const SHENG_UI_STATE *ui, INT32 x, INT32 y)
{
    BOOLEAN curved = ui->view == SHENG_VIEW_MAIN && ui->curved_home;
    if (curved && inside(ui->systems, x, y)) {
        SYSTEM_SPAN s = system_span(ui, y);
        x = x*256+128;
        if (x >= s.left && x < s.split-s.gap) return 0;
        if (x >= s.split+s.gap && x < s.right) return 1;
        return -1;
    }
    for (UINT32 i = curved ? 2 : 0; i < ui->card_count; i++) {
        SHENG_RECT r = ui->card_rects[i];
        if (!inside(r, x, y)) continue;
        INT32 row = (INT32)smaller((UINT32)(y-r.y), (UINT32)(r.y+r.h-1-y));
        INT32 inset = (arc_inset(row, button_radius(r))+127)/256;
        if (x >= r.x+inset && x < r.x+r.w-inset) return (INTN)i;
    }
    return -1;
}

static SHENG_COLOR mix(SHENG_COLOR a, SHENG_COLOR b, UINT32 t)
{
    return sheng_rgb((a.Red*(255-t)+b.Red*t)/255, (a.Green*(255-t)+b.Green*t)/255,
                     (a.Blue*(255-t)+b.Blue*t)/255);
}

static VOID centered(SHENG_SURFACE *s, SHENG_RECT r, const char *str, SHENG_FONT_ID f, SHENG_COLOR ink)
{
    f = fit(f, str, r.w, r.h);
    INT32 w = (INT32)sheng_font_measure(f, str, 0);
    text(s, r.x+(r.w-w)/2, r.y, w+1, r.h, str, f, ink);
}

static VOID span_fill(SHENG_SURFACE *s, INT32 row, INT32 left, INT32 right, SHENG_COLOR color)
{
    if (left >= right) return;
    INT32 first = left >> 8, last = right >> 8;
    if (first < last) {
        sheng_surf_fill_rect(s, first, row, 1, 1, mix(MD_SURFACE, color, 255-(left & 255)));
        sheng_surf_fill_rect(s, first+1, row, last-first-1, 1, color);
    }
    UINT32 coverage = first == last ? (UINT32)(right-left) : (UINT32)(right & 255);
    sheng_surf_fill_rect(s, last, row, 1, 1, mix(MD_SURFACE, color, coverage));
}

static INT32 touch_radius(const SHENG_UI_STATE *ui)
{
    return ui->systems.h / 5;
}

/* 柔边从实际触点展开，沿当前曲面的轮廓裁切。 */
static VOID paint_touch(SHENG_SURFACE *s, const SHENG_UI_STATE *ui, INT32 row,
                        SHENG_RECT band, INT32 left, INT32 right, SHENG_COLOR fill, SHENG_COLOR ink)
{
    INT32 dy = band.y+row-ui->press_y;
    if (dy < 0) dy = -dy;
    INT32 radius = touch_radius(ui)*(2+(INT32)ui->press_frame)/5;
    if (dy >= radius) return;

    INT32 center = ui->press_x*256+128;
    INT32 origin = band.x*256;
    for (INT32 layer = 12; layer > 0; layer--) {
        INT32 r = radius*layer/12;
        if (dy >= r) break;
        INT32 extent = r*256-arc_inset(r-1-dy, r);
        INT32 lo = center-extent > left ? center-extent : left;
        INT32 hi = center+extent < right ? center+extent : right;
        INT32 first = (lo-origin+255)>>8, last = (hi-origin)>>8;
        if (first < last)
            sheng_surf_fill_rect(s, first, row, last-first, 1, mix(fill, ink, (UINT32)(13-layer)*3));
    }
}

static VOID paint_systems(SHENG_SURFACE *s, const SHENG_UI_STATE *ui, SHENG_RECT band)
{
    SHENG_RECT stage = ui->systems;
    for (INT32 row = 0; row < band.h; row++) {
        INT32 y = band.y+row;
        SYSTEM_SPAN span = system_span(ui, y);
        UINT32 tint = (UINT32)((y-stage.y)*255/stage.h);
        SHENG_COLOR nix = mix(MD_PRIMARY, sheng_rgb(184,174,227), tint);
        SHENG_COLOR android = mix(sheng_rgb(84,76,107), MD_TERTIARY, tint);
        INT32 origin = band.x*256;
        span_fill(s, row, span.left-origin, span.split-span.gap-origin, nix);
        span_fill(s, row, span.split+span.gap-origin, span.right-origin, android);
        if (ui->pressed_card == 0)
            paint_touch(s, ui, row, band, span.left, span.split-span.gap, nix, MD_ON_PRIMARY);
        if (ui->pressed_card == 1)
            paint_touch(s, ui, row, band, span.split+span.gap, span.right, android, MD_ON_TERTIARY);
    }
    for (UINT32 i = 0; i < 2; i++) {
        SHENG_RECT r = ui->card_rects[i];
        const char *label = ui->boot_systems[i].name;
        SHENG_COLOR ink = i ? MD_ON_TERTIARY : MD_ON_PRIMARY;
        r.x -= band.x;
        r.y -= band.y;
        if (r.y >= band.h || r.y+r.h <= 0) continue;
        SHENG_FONT_ID font = fit(ui->display, label, r.w, r.h*4/5);
        /* 最小字号仍放不下时，在本侧标题框内省略，焦点线遵守相同边界。 */
        INT32 w = (INT32)smaller(sheng_font_measure(font, label, 0), (UINT32)r.w);
        text(s, r.x+(r.w-w)/2, r.y, w, r.h, label, font, ink);
        if (ui->keyboard_focus && ui->selected == i) {
            INT32 thick = 2+r.h/50;
            sheng_surf_fill_rect(s, r.x+(r.w-w)/2, r.y+r.h-thick*2, w, thick, ink);
        }
    }
    SHENG_RECT timer = ui->timer;
    if (ui->timer_on_curve && ui->countdown_active &&
        timer.y < band.y+band.h && timer.y+timer.h > band.y) {
        char time[20] = "";
        number(time, sizeof(time), ui->countdown_secs);
        append(time, sizeof(time), "s");
        INT32 d = timer.h*3/5, pen = 1+d/13;
        INT32 x = timer.x-band.x, y = timer.y-band.y+(timer.h-d)/2;
        sheng_surf_round_rect(s, x, y, d, d, d/2, pen, MD_PRIMARY, MD_ON_PRIMARY);
        sheng_surf_fill_rect(s, x+d/2-pen/2, y+d/4, pen, d/4+pen, MD_ON_PRIMARY);
        sheng_surf_fill_rect(s, x+d/2, y+d/2, d/5, pen, MD_ON_PRIMARY);
        text(s, x+d+d/3, timer.y-band.y, timer.w-d-d/3, timer.h, time, fit(ui->body,time,timer.w-d-d/3,timer.h), MD_ON_PRIMARY);
    }
}

static VOID draw_system_region(SHENG_GFX *g, const SHENG_UI_STATE *ui, SHENG_RECT r)
{
    for (INT32 y = 0; y < r.h; y += STRIP_HEIGHT) {
        SHENG_RECT band = {r.x, r.y+y, r.w, (INT32)smaller(STRIP_HEIGHT, (UINT32)(r.h-y))};
        if (!begin(g, band)) return;
        paint_systems(&g->surface, ui, band);
        commit(g, band);
    }
}

VOID sheng_ui_draw_timer(SHENG_GFX *g, const SHENG_UI_STATE *ui)
{
    SHENG_RECT r = ui->timer;
    if (ui->timer_on_curve) {
        draw_system_region(g, ui, r);
    } else if (begin(g, r)) {
        if (ui->countdown_active) {
            char time[20] = "";
            number(time, sizeof(time), ui->countdown_secs);
            append(time, sizeof(time), "s");
            centered(&g->surface, (SHENG_RECT){0, 0, r.w, r.h}, time, ui->body, MD_ON_VARIANT);
        }
        commit(g, r);
    }
}

/* 先排成完整的行再绘制，跨带重绘和窄屏显示使用相同的断行位置。 */
static UINT32 lines_for(const char *src, SHENG_FONT_ID f, INT32 width, char rows[][112], UINT32 limit)
{
    UINT32 count = 0;
    while (*src && count < limit) {
        char *line = rows[count++];
        UINT32 n = 0, space = 0;
        while (src[n] && n < 111) {
            UINT32 next = n+1;
            while (((UINT8)src[next] & 0xc0U) == 0x80U) next++;
            if (next >= 112) break;
            for (UINT32 j = n; j < next; j++) line[j] = src[j];
            line[next] = 0;
            if (n && (INT32)sheng_font_measure(f, line, 0) > width) break;
            n = next;
            if (src[n] == ' ') space = n;
        }
        if (src[n] && space) n = space;
        line[n] = 0;
        src += n;
        while (*src == ' ') src++;
    }
    return *src ? limit+1 : count;
}

static VOID multiline(SHENG_SURFACE *s, SHENG_RECT r, const char *label,
                      SHENG_FONT_ID f, SHENG_COLOR ink)
{
    char rows[8][112];
    const SHENG_FONT_ID sizes[] = {f, SHENG_FONT_LABEL, SHENG_FONT_COMPACT_TITLE,
                                   SHENG_FONT_CAPTION, SHENG_FONT_MICRO};
    for (UINT32 i = 0; i < sizeof(sizes)/sizeof(sizes[0]); i++) {
        SHENG_FONT_ID face = sizes[i];
        if (SHENG_FONT_BANKS[face].px_size > SHENG_FONT_BANKS[f].px_size) continue;
        INT32 step = SHENG_FONT_BANKS[face].line_height;
        UINT32 n = lines_for(label, face, r.w, rows, 8);
        if (n > 8 || ((INT32)n*step > r.h && face != SHENG_FONT_MICRO)) continue;
        INT32 y = r.y+(r.h-(INT32)n*step)/2;
        for (UINT32 j = 0; j < n; j++, y += step) text(s, r.x, y, r.w, step, rows[j], face, ink);
        return;
    }
}

static BOOLEAN same_text(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static const char *entry_label(const SHENG_UI_SYSTEM *system, UINT32 index, char *short_name, UINTN cap)
{
    const SHENG_BLS_ENTRY *e = &system->entries[index];
    /* 自定义标题相同时，文件名是能唯一识别实际启动条目的字段。 */
    for (UINT32 i = 0; i < system->count; i++) {
        if (i != index && same_text(e->title, system->entries[i].title)) return e->filename;
    }
    char standard[48] = "NixOS Generation ";
    if (e->has_gen_num) {
        number(standard, sizeof(standard), e->gen_num);
        if (!e->title[0] || same_text(standard, e->title)) {
            append(short_name, cap, standard+6);
            return short_name;
        }
    }
    return e->title[0] ? e->title : e->filename;
}

static VOID paint_button(SHENG_SURFACE *s, const SHENG_UI_STATE *ui, UINT32 i, INT32 y)
{
    SHENG_RECT r = ui->card_rects[i];
    SHENG_UI_CARD c = ui->cards[i];
    BOOLEAN selected = c.action == SHENG_CARD_SELECT_ENTRY && (UINT32)c.entry_idx == ui->gen_entry;
    BOOLEAN launch = c.action == SHENG_CARD_BOOT_VERSION;
    BOOLEAN system_row = ui->view == SHENG_VIEW_MAIN && c.entry_idx >= 0 &&
                         (!ui->curved_home || i < 2);
    BOOLEAN link = c.action == SHENG_CARD_OPEN_TOOLS || c.action == SHENG_CARD_BACK_TO_MAIN ||
                   c.action == SHENG_CARD_NEXT_GEN_PAGE || c.action == SHENG_CARD_PREV_GEN_PAGE ||
                   c.action == SHENG_CARD_NEXT_SYSTEM_PAGE || c.action == SHENG_CARD_PREV_SYSTEM_PAGE;
    SHENG_COLOR fill = launch ? MD_PRIMARY : selected ? MD_TERTIARY : link ? MD_SURFACE : MD_CONTAINER;
    SHENG_COLOR ink = launch ? MD_ON_PRIMARY : link ? MD_ON_VARIANT : MD_ON_SURFACE;
    if ((INT32)i == ui->pressed_card) fill = mix(fill, ink, 25);
    INT32 pen = 1+r.w/390;
    BOOLEAN focus = ui->keyboard_focus && ui->selected == i;
    INT32 border = focus ? pen : link ? 1+r.w/800 : 0;
    sheng_surf_round_rect(s, 0, -y, r.w, r.h, button_radius(r), border, fill,
                          focus ? (launch ? MD_ON_PRIMARY : MD_PRIMARY) : MD_OUTLINE);
    SHENG_RECT region = {0, -y, r.w, r.h};
    if (system_row) {
        INT32 pad = r.w/22;
        region.x = pad;
        region.w -= 2*pad;
        if (c.action == SHENG_CARD_OPEN_VERSIONS) {
            INT32 size = r.h/3;
            glyph(s, r.w-pad-size, (r.h-size)/2-y, size, SHENG_ICON_FORWARD, MD_ON_VARIANT);
            region.w -= pad+size;
        }
        multiline(s, region, ui->boot_systems[c.entry_idx].name, ui->body, MD_ON_SURFACE);
        return;
    }
    if (c.action == SHENG_CARD_SELECT_ENTRY) {
        const SHENG_UI_SYSTEM *system = &ui->boot_systems[ui->versions_system];
        const SHENG_BLS_ENTRY *e = &system->entries[c.entry_idx];
        INT32 pad = r.w/22, radio = (INT32)SHENG_FONT_BANKS[ui->body].px_size/2;
        INT32 cx = pad+radio/2, cy = r.h/2-y;
        sheng_surf_circle(s, cx, cy, radio/2, selected ? MD_PRIMARY : MD_OUTLINE);
        sheng_surf_circle(s, cx, cy, radio/2-pen, fill);
        if (selected) sheng_surf_circle(s, cx, cy, radio/4, MD_PRIMARY);
        region.x = cx+radio/2+pad/2;
        region.w -= region.x+pad;
        if (e->is_default) {
            INT32 w = (INT32)sheng_font_measure(ui->small, "Default", 0);
            text(s, r.w-pad-w, -y, w+1, r.h, "Default", ui->small, MD_ON_SURFACE);
            region.w -= w+pad/2;
        }
        char gen[48] = "";
        multiline(s, region, entry_label(system, (UINT32)c.entry_idx, gen, sizeof(gen)), ui->body, MD_ON_SURFACE);
        return;
    }
    const char *label;
    const UINT8 *icon = NULL;
    switch (c.action) {
    case SHENG_CARD_OPEN_VERSIONS: label = "Generations"; icon = SHENG_ICON_GENERATIONS; break;
    case SHENG_CARD_OPEN_TOOLS: label = "Tools"; break;
    case SHENG_CARD_BACK_TO_MAIN: label = "Back"; icon = SHENG_ICON_BACK; break;
    case SHENG_CARD_REBOOT: label = "Restart"; break;
    case SHENG_CARD_NEXT_GEN_PAGE:
    case SHENG_CARD_PREV_GEN_PAGE:
    case SHENG_CARD_NEXT_SYSTEM_PAGE:
    case SHENG_CARD_PREV_SYSTEM_PAGE: {
        INT32 size = (INT32)smaller((UINT32)r.h/2, (UINT32)r.w/2);
        glyph(s, (r.w-size)/2, (r.h-size)/2-y, size,
              c.action == SHENG_CARD_NEXT_GEN_PAGE || c.action == SHENG_CARD_NEXT_SYSTEM_PAGE ?
              SHENG_ICON_FORWARD : SHENG_ICON_BACK, ink);
        return;
    }
    default: label = "Start"; break;
    }
    INT32 size = icon ? SHENG_FONT_BANKS[ui->body].px_size : 0;
    INT32 offset = size+size/3;
    SHENG_FONT_ID f = fit(ui->body, label, r.w-offset-r.w/12, r.h);
    INT32 w = (INT32)sheng_font_measure(f, label, 0);
    INT32 x = (r.w-w-offset)/2;
    if (icon) glyph(s, x, (r.h-size)/2-y, size, icon, ink);
    text(s, x+offset, -y, w+1, r.h, label, f, ink);
}

VOID sheng_ui_draw_card(SHENG_GFX *g, const SHENG_UI_STATE *ui, UINT32 i)
{
    if (i >= ui->card_count) return;
    if (ui->view == SHENG_VIEW_MAIN && ui->curved_home && i < 2) {
        SHENG_RECT r = ui->systems;
        /* 曲线单调，取端点即可包住对应按压面的全部像素。 */
        if (i == 0) {
            r.w = (system_span(ui, r.y).split+255)/256-r.x;
        } else {
            INT32 left = system_span(ui, r.y+r.h-1).split/256;
            r.w -= left-r.x;
            r.x = left;
        }
        draw_system_region(g, ui, r);
        return;
    }
    SHENG_RECT r = ui->card_rects[i];
    for (INT32 y = 0; y < r.h; y += STRIP_HEIGHT) {
        SHENG_RECT band = {r.x, r.y+y, r.w, (INT32)smaller(STRIP_HEIGHT, (UINT32)(r.h-y))};
        if (!begin(g, band)) return;
        paint_button(&g->surface, ui, i, y);
        commit(g, band);
    }
}

VOID sheng_ui_draw_focus(SHENG_GFX *g, const SHENG_UI_STATE *ui, UINT32 i)
{
    if (ui->view == SHENG_VIEW_MAIN && ui->curved_home && i < 2) draw_system_region(g, ui, ui->card_rects[i]);
    else sheng_ui_draw_card(g, ui, i);
}

VOID sheng_ui_draw_touch(SHENG_GFX *g, const SHENG_UI_STATE *ui, UINT32 i)
{
    if (ui->view != SHENG_VIEW_MAIN || !ui->curved_home || i >= 2) {
        sheng_ui_draw_card(g, ui, i);
        return;
    }
    SHENG_RECT stage = ui->systems;
    INT32 radius = touch_radius(ui)+1;
    INT32 x0 = ui->press_x-radius, y0 = ui->press_y-radius;
    INT32 x1 = ui->press_x+radius+1, y1 = ui->press_y+radius+1;
    if (x0 < stage.x) x0 = stage.x;
    if (y0 < stage.y) y0 = stage.y;
    if (x1 > stage.x+stage.w) x1 = stage.x+stage.w;
    if (y1 > stage.y+stage.h) y1 = stage.y+stage.h;
    if (x1 > x0 && y1 > y0)
        draw_system_region(g, ui, (SHENG_RECT){x0, y0, x1-x0, y1-y0});
}

VOID sheng_ui_draw_footer(SHENG_GFX *g, const SHENG_UI_STATE *ui)
{
    SHENG_RECT r = ui->footer;
    for (INT32 y = 0; y < r.h; y += STRIP_HEIGHT) {
        SHENG_RECT band = {r.x, r.y+y, r.w, (INT32)smaller(STRIP_HEIGHT, (UINT32)(r.h-y))};
        if (!begin(g, band)) return;
        if (ui->status_msg[0]) {
            if (ui->status_is_error) sheng_surf_fill_rect(&g->surface, 0, 0, r.w, band.h, MD_ERROR_CONTAINER);
            multiline(&g->surface, (SHENG_RECT){r.w/50,-y,r.w*96/100,r.h}, ui->status_msg, ui->small,
                      ui->status_is_error ? MD_ON_ERROR_CONTAINER : MD_ON_SURFACE);
        }
        commit(g, band);
    }
}

VOID sheng_ui_draw_stage(SHENG_GFX *g, const SHENG_UI_STATE *ui)
{
    UINT32 first = 0;
    if (ui->view == SHENG_VIEW_MAIN && ui->curved_home) {
        draw_system_region(g, ui, ui->systems);
        if (ui->countdown_active && !ui->timer_on_curve) sheng_ui_draw_timer(g, ui);
        first = 2;
    } else {
        SHENG_RECT r = ui->narrow ? box(ui,45,40,600,74) : box(ui,150,40,480,74);
        const SHENG_UI_SYSTEM *versions = &ui->boot_systems[ui->versions_system];
        const char *label = ui->view == SHENG_VIEW_MAIN ? "Systems" :
            ui->view == SHENG_VIEW_TOOLS ? "Tools" :
            versions->action == SHENG_CARD_BOOT_DEFAULT_NIXOS ? "Generations" : versions->name;
        for (INT32 y = 0; y < r.h; y += STRIP_HEIGHT) {
            SHENG_RECT band = {r.x,r.y+y,r.w,(INT32)smaller(STRIP_HEIGHT,(UINT32)(r.h-y))};
            if (!begin(g, band)) return;
            text(&g->surface, 0,-y,r.w,r.h,label,fit(ui->heading,label,r.w,r.h),MD_ON_SURFACE);
            commit(g, band);
        }
        UINT32 pages = ui->view == SHENG_VIEW_MAIN ? ui->system_pages : ui->gen_total_pages;
        UINT32 current = ui->view == SHENG_VIEW_MAIN ? ui->system_page : ui->gen_page;
        if (ui->view != SHENG_VIEW_TOOLS && pages > 1) {
            SHENG_RECT page = ui->narrow ? box(ui,204,505,145,73) : box(ui,246,505,110,73);
            char label[20] = "";
            number(label, sizeof(label), current+1);
            append(label, sizeof(label), "/");
            number(label, sizeof(label), pages);
            for (INT32 y = 0; y < page.h; y += STRIP_HEIGHT) {
                SHENG_RECT band = {page.x,page.y+y,page.w,(INT32)smaller(STRIP_HEIGHT,(UINT32)(page.h-y))};
                if (!begin(g, band)) return;
                centered(&g->surface, (SHENG_RECT){0,-y,page.w,page.h}, label, ui->body, MD_ON_VARIANT);
                commit(g, band);
            }
        }
        if (ui->view == SHENG_VIEW_MAIN) sheng_ui_draw_timer(g, ui);
        if (ui->view == SHENG_VIEW_GENERATIONS && !versions->count) {
            r = box(ui, 100, 240, 800, 40);
            if (r.h > STRIP_HEIGHT) r.h = STRIP_HEIGHT;
            if (begin(g,r)) {
                centered(&g->surface,(SHENG_RECT){0,0,r.w,r.h},"No entries",ui->body,MD_ON_VARIANT);
                commit(g,r);
            }
        }
    }
    for (UINT32 i = first; i < ui->card_count; i++) sheng_ui_draw_card(g, ui, i);
}

VOID sheng_ui_draw_full(SHENG_GFX *g, const SHENG_UI_STATE *ui)
{
    sheng_gfx_fill_screen(g, MD_SURFACE);
    sheng_ui_draw_stage(g, ui);
    if (ui->status_msg[0]) sheng_ui_draw_footer(g, ui);
}
