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

#define STRIP_HEIGHT 96
#define BG 0x10161F
#define DOCK 0x213249
#define SOFT 0xB7DDFF
#define PAPER 0xF7FBFF
#define BLUE 0x5277C3
#define ICE 0x7EBAE4

typedef struct { UINT32 row, w, h; } Mask;
typedef struct { INT32 mask, x, y, advance; } Glyph;
typedef struct {
    const char *id, *name;
    UINT32 icon, size, base, ink, dark, light;
} Brand;
#include "sheng_ui_assets.h"

static const char *const actions[] = {"Fastboot", "Recovery", "Restart", "Power Off"};
static const UINT32 icons[] = {ICON_USB, ICON_MEDICAL_SERVICES, ICON_RESTART_ALT, ICON_POWER_SETTINGS_NEW};

static INT32 scale(const SHENG_UI_STATE *ui, INT32 n)
{
    return (n * ui->canvas.w + 762) / 1524;
}

static SHENG_RECT box(const SHENG_UI_STATE *ui, INT32 x, INT32 y, INT32 w, INT32 h)
{
    INT32 l = scale(ui,x), t = scale(ui,y);
    return (SHENG_RECT){ui->canvas.x+l, ui->canvas.y+t, scale(ui,x+w)-l, scale(ui,y+h)-t};
}

VOID sheng_ui_compute_layout(SHENG_UI_STATE *ui, UINT32 w, UINT32 h)
{
    UINT32 cw = smaller(smaller(w,8192), smaller(h,8192)*3/2);
    UINT32 ch = (cw*2+1)/3;
    ui->canvas = (SHENG_RECT){(INT32)(w-cw)/2, (INT32)(h-ch)/2, (INT32)cw, (INT32)ch};
    ui->systems = box(ui,84,92,1356,672);
    ui->footer = box(ui,32,935,1460,76);
    ui->pressed_card = -1;
}

UINT32 sheng_ui_required_scratch_pixels(const SHENG_UI_STATE *ui)
{
    return ui->canvas.w * STRIP_HEIGHT;
}

static VOID add(SHENG_UI_STATE *ui, SHENG_CARD_ACTION action, INT32 entry,
                INT32 x, INT32 y, INT32 w, INT32 h, INT32 a, INT32 b, INT32 c, INT32 d)
{
    UINT32 i = ui->card_count++;
    ui->cards[i] = (SHENG_UI_CARD){action, entry, {x,y,w,h}, {a,b,c,d}};
    ui->card_rects[i] = box(ui,x,y,w,h);
}

INTN sheng_ui_hit_test(const SHENG_UI_STATE *ui, INT32 x, INT32 y)
{
    for (UINT32 i = 0; i < ui->card_count; i++) {
        SHENG_RECT r = ui->card_rects[i];
        INT32 l = x-r.x, t = y-r.y;
        if (l < 0 || t < 0 || l >= r.w || t >= r.h) continue;
        for (UINT32 j = 0; j < 4; j++) {
            INT32 rad = scale(ui,ui->cards[i].radii[j]);
            INT32 u = rad - ((j == 1 || j == 2) ? r.w-1-l : l);
            INT32 v = rad - (j >= 2 ? r.h-1-t : t);
            if (u > 0 && v > 0 && u*u+v*v > rad*rad) return -1;
        }
        return i;
    }
    return -1;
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
    if (cat->android_a_configured)
        ui->boot_systems[ui->system_count++] =
            (SHENG_UI_SYSTEM){"Android", SHENG_CARD_BOOT_ANDROID_A, NULL, 0, -1};
    ui->system_pages = ui->system_count <= 6 ? 1 : (ui->system_count+4)/5;
}

static VOID home_cards(SHENG_UI_STATE *ui)
{
    UINT32 page = ui->system_page, pages = ui->system_pages;
    UINT32 k = ui->system_count / pages, extra = ui->system_count % pages;
    UINT32 first = page * k + smaller(page, extra), n = k + (page < extra);
    INT32 tx = 418, ty = 670;
    for (UINT32 j = 0; j < n; j++) {
        UINT32 idx = first + j;
        const SHENG_UI_SYSTEM *sys = &ui->boot_systems[idx];
        SHENG_CARD_ACTION a = sys->count > 1 ? SHENG_CARD_OPEN_VERSIONS : sys->action;
        if (n == 1) {
            add(ui, a, idx, 380, 92, 764, 672, 212, 212, 212, 212);
            tx = 762;
            ty = 682;
        } else if (n <= 3) {
            if (!j)
                add(ui, a, idx, 84, 92, 668, 672, 244, 44, 44, 244);
            else if (n == 2)
                add(ui, a, idx, 772, 92, 668, 672, 44, 244, 244, 44);
            else if (j == 1)
                add(ui, a, idx, 772, 92, 668, 326, 44, 190, 44, 44);
            else
                add(ui, a, idx, 772, 438, 668, 326, 44, 44, 190, 44);
        } else {
            INT32 top = n == 6 ? 3 : 2, row = (INT32)j >= top;
            INT32 cols = row ? (INT32)n - top : top, col = (INT32)j - row * top;
            INT32 r = cols == 3 ? 132 : 174;
            INT32 x = 84 + (1376 * col + 1) / cols, end = 64 + (1376 * (col + 1) + 1) / cols;
            add(ui, a, idx, x, 92 + 346 * row, end - x, 326, !row && !col ? r : 40,
                !row && col == cols - 1 ? r : 40, row && col == cols - 1 ? r : 40, row && !col ? r : 40);
            tx = n == 6 ? 303 : 524;
            ty = n == 6 ? 370 : 304;
        }
    }
    ui->system_cards = ui->card_count;
    ui->timer = box(ui, tx - 140, ty - 26, 295, 52);
    if (page) add(ui, SHENG_CARD_PREV_SYSTEM_PAGE, 0, 84, 818, 116, 100, 50, 50, 50, 50);
    for (INT32 i = 0; i < 4; i++) {
        INT32 l = i ? 18 : 50, r = i == 3 ? 50 : 18;
        add(ui, SHENG_CARD_OPEN_CONFIRM, i, 245 + 262 * i, 818, 248, 100, l, r, r, l);
    }
    if (page + 1 < pages) add(ui, SHENG_CARD_NEXT_SYSTEM_PAGE, 0, 1324, 818, 116, 100, 50, 50, 50, 50);
}

static VOID generation_cards(SHENG_UI_STATE *ui)
{
    const SHENG_UI_SYSTEM *sys = &ui->boot_systems[ui->versions_system];
    INT32 def = sys->default_index;
    if (def < 0 && sys->action == SHENG_CARD_BOOT_LINUX_ENTRY && sys->count) def = 0;
    /* 目录截断时仍可委托标准引导器解析默认项，不能隐藏任一可选代。 */
    UINT32 others = sys->count - (def >= 0);
    ui->gen_total_pages = others ? 1 + (others - 1) / SHENG_UI_GEN_PER_PAGE : 1;
    if (ui->gen_page >= ui->gen_total_pages) ui->gen_page = 0;
    UINT32 start = ui->gen_page * SHENG_UI_GEN_PER_PAGE;
    UINT32 n = smaller(others - start, SHENG_UI_GEN_PER_PAGE);
    add(ui, SHENG_CARD_BOOT_VERSION, def, 84, 92, 668, 672, 244, 44, 44, 244);
    for (UINT32 j = 0; j < n; j++) {
        INT32 idx = start + j;
        if (def >= 0 && idx >= def) idx++;
        INT32 x = 772 + 346 * (j % 2), y = 92 + 346 * (j / 2);
        INT32 w = n == 1 || (n == 3 && j == 2) ? 668 : 326, h = n <= 2 ? 672 : 326;
        add(ui, SHENG_CARD_BOOT_VERSION, idx, x, y, w, h, 40, y == 92 && x + w == 1440 ? 152 : 40,
            y + h == 764 && x + w == 1440 ? 152 : 40, 40);
    }
    ui->system_cards = ui->card_count;
    add(ui, SHENG_CARD_BACK_TO_MAIN, 0, 84, 818, 152, 100, 50, 50, 50, 50);
    if (ui->gen_page) add(ui, SHENG_CARD_PREV_GEN_PAGE, 0, 829, 818, 124, 100, 50, 50, 50, 50);
    if (ui->gen_page + 1 < ui->gen_total_pages)
        add(ui, SHENG_CARD_NEXT_GEN_PAGE, 0, 1259, 818, 124, 100, 50, 50, 50, 50);
}

VOID sheng_ui_build_cards(SHENG_UI_STATE *ui, const SHENG_BLS_CATALOG *cat)
{
    if (!ui->system_pages) sheng_ui_set_systems(ui, cat, NULL);
    ui->system_cards = ui->card_count = 0;
    if (ui->view == SHENG_VIEW_MAIN)
        home_cards(ui);
    else if (ui->view == SHENG_VIEW_GENERATIONS)
        generation_cards(ui);
    else {
        add(ui, SHENG_CARD_BACK_TO_MAIN, 0, 470, 715, 284, 106, 53, 20, 20, 53);
        add(ui, SHENG_CARD_CONFIRM, 0, 770, 715, 284, 106, 20, 53, 53, 20);
    }
    if (ui->selected >= ui->card_count) ui->selected = 0;
}

typedef struct {
    SHENG_SURFACE *s;
    const SHENG_UI_STATE *ui;
    SHENG_RECT band;
} Painter;

static SHENG_COLOR rgb(UINT32 c) { return sheng_rgb(c >> 16, c >> 8, c); }

static INT32 sx(const Painter *p, INT32 x) { return p->ui->canvas.x + scale(p->ui, x) - p->band.x; }

static INT32 sy(const Painter *p, INT32 y) { return p->ui->canvas.y + scale(p->ui, y) - p->band.y; }

static VOID pill(Painter *p, INT32 x, INT32 y, INT32 w, INT32 h, UINT32 color)
{
    SHENG_RECT r = box(p->ui, x, y, w, h);
    INT32 radius = r.h / 2;
    sheng_surf_round_rect_radii(p->s, r.x - p->band.x, r.y - p->band.y, r.w, r.h, radius, radius, radius,
                                radius, 0, rgb(color), rgb(color));
}

static VOID unpack(UINT8 *dst, UINT32 offset, UINT32 w)
{
    const UINT8 *src = coverage + offset;
    for (UINT32 x = 0; x < w;) {
        UINT8 value = *src++;
        UINT32 n = value && value != 255 ? 1 : *src++;
        while (n--) dst[x++] = value;
    }
}

/* 只展开当前采样的两行。采样位置相对完整遮罩，脏矩形不改变插值。 */
static VOID mask(Painter *p, UINT32 id, INT32 x, INT32 y, INT32 w, INT32 h, UINT32 color)
{
    const Mask *m = &masks[id];
    UINT8 buf[MAX_ROW * 2];
    if (w <= 0 || h <= 0 || x + w <= 0 || x >= p->band.w) return;
    for (INT32 j = y < 0 ? -y : 0; j < h && j + y < p->band.h; j++) {
        UINT32 v = h > 1 ? j * (m->h - 1) * 256 / (h - 1) : 0;
        UINT32 row = v >> 8, f = v & 255;
        unpack(buf, row_start[m->row + row], m->w);
        if (f) {
            unpack(buf + m->w, row_start[m->row + row + 1], m->w);
            for (UINT32 i = 0; i < m->w; i++) buf[i] = (buf[i] * (256 - f) + buf[m->w + i] * f + 128) >> 8;
        }
        sheng_surf_alpha_mask_scaled(p->s, x, y + j, w, 1, buf, m->w, 1, rgb(color), 255);
    }
}

static VOID mark(Painter *p, UINT32 id, INT32 x, INT32 y, INT32 size, UINT32 color)
{
    INT32 d = scale(p->ui, size);
    mask(p, id, sx(p, x) - d / 2, sy(p, y) - d / 2, d, d, color);
}

static UINT32 slot(char c) { return c >= 32 && c <= 126 ? c - 32 : '?' - 32; }

#define TRACK ((FONT_UNITS * 32 + 500) / 1000)
static INT32 measure(const char *s)
{
    INT32 width = 0;
    for (; *s; s++) width += glyphs[slot(*s)].advance - (width ? TRACK : 0);
    return width;
}

static INT32 muldiv(INT32 a, INT32 b, INT32 c) { return ((INT64)a * b + (a < 0 ? -c / 2 : c / 2)) / c; }

static VOID word(Painter *p, const char *s, INT32 x, INT32 y, INT32 size, UINT32 color, INT32 limit)
{
    INT32 width = measure(s);
    if (!width) return;
    INT32 px = scale(p->ui, size), max = scale(p->ui, limit);
    if ((INT64)px * width > (INT64)max * FONT_UNITS) px = max * FONT_UNITS / width;
    if (px <= 0) return;
    INT32 baseline = sy(p, y) + muldiv(px, 36, 100);
    if (baseline + px / 2 < 0 || baseline - px > p->band.h) return;
    INT32 bank = px <= 40 ? 0 : px <= 90 ? 1 : 2;
    if (px > 185) {
        bank = 3;
        for (const char *q = s; *q; q++)
            if (*q < '0' || *q > '9') bank = 2;
    }
    static const INT32 em[] = {32, 68, 172, 208};
    INT32 pen = -width / 2;
    for (; *s; s++) {
        const Glyph *g = &glyphs[95 * bank + slot(*s)];
        if (g->mask) {
            const Mask *m = &masks[g->mask];
            mask(p, g->mask, sx(p, x) + muldiv(pen, px, FONT_UNITS) + muldiv(g->x, px, em[bank]),
                 baseline + muldiv(g->y, px, em[bank]), muldiv(m->w, px, em[bank]),
                 muldiv(m->h, px, em[bank]), color);
        }
        pen += g->advance - TRACK;
    }
}

static char lower(char ch) { return ch >= 'A' && ch <= 'Z' ? ch + 32 : ch; }

static BOOLEAN matches(const char *s, const char *id)
{
    const char *start = s;
    for (; *s; s++) {
        /* 避免把 aarch64 等架构后缀识别为 Arch Linux。 */
        if (s != start && lower(s[-1]) >= 'a' && lower(s[-1]) <= 'z') continue;
        const char *a = s, *b = id;
        while (*a && *b) {
            if (*a == '-' || *a == '_' || *a == ' ') {
                a++;
                continue;
            }
            if (lower(*a) != *b) break;
            a++;
            b++;
        }
        if (!*b) return TRUE;
    }
    return FALSE;
}

static const Brand *brand(const SHENG_UI_SYSTEM *sys)
{
    const UINT32 last = sizeof(brands) / sizeof(brands[0]) - 1;
    const char *fields[] = {sys->name, sys->count ? sys->entries[0].filename : NULL};
    for (UINT32 j = 0; j < 2 && fields[j]; j++)
        for (UINT32 i = 0; i < last; i++)
            if (matches(fields[j], brands[i].id)) return &brands[i];
    return &brands[last];
}

static VOID flake(Painter *p, INT32 x, INT32 y, INT32 d)
{
    mark(p, ICON_BLUE, x, y, d, BLUE);
    mark(p, ICON_ICE, x, y, d, ICE);
}

static VOID emblem(Painter *p, const Brand *b, BOOLEAN def, INT32 x, INT32 y, INT32 d, UINT32 flower)
{
    BOOLEAN nix = b->icon == ICON_NIXOS;
    if (def) {
        mark(p, ICON_BLOOM, x, y, d, flower);
        if (nix)
            flake(p, x, y, muldiv(d, 625, 1000));
        else
            mark(p, b->icon, x, y, muldiv(d, 56 * b->size, 10000), b->light);
    } else {
        d = muldiv(d, b->size, 100);
        if (nix && !MIST && !STEEL)
            flake(p, x, y, d);
        else
            mark(p, b->icon, x, y, d, STEEL ? COLOR_ACCENT : MIST ? b->light : b->dark);
    }
}

static VOID timer(Painter *p, INT32 x, INT32 y, INT32 k)
{
    if (!p->ui->countdown_active) return;
    char secs[16] = "";
    number(secs, sizeof(secs), p->ui->countdown_secs);
    append(secs, sizeof(secs), "s");
    INT32 w = scale(p->ui, muldiv(176, k, 100)), h = scale(p->ui, muldiv(18, k, 100));
    mask(p, ICON_WAVE, sx(p, x - muldiv(35, k, 100)) - w / 2, sy(p, y) - h / 2, w, h, COLOR_ACCENT);
    INT32 dot = muldiv(8, k, 100);
    pill(p, x + muldiv(69, k, 100) - dot / 2, y - dot / 2, dot, dot, COLOR_ACCENT);
    word(p, secs, x + muldiv(107, k, 100), y, muldiv(34, k, 100), COLOR_ACCENT, muldiv(74, k, 100));
}

static VOID system_card(Painter *p, const SHENG_UI_CARD *card)
{
    const SHENG_UI_SYSTEM *sys = &p->ui->boot_systems[card->entry_idx];
    const Brand *b = brand(sys);
    SHENG_RECT r = card->logical;
    BOOLEAN def = card->entry_idx == 0;
    UINT32 ink = def ? COLOR_SELECTEDINK : COLOR_INK;
    INT32 cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    if (r.h == 672) {
        BOOLEAN single = r.w == 764;
        emblem(p, b, def, cx,
               r.y + (single ? 236
                      : def  ? 238
                             : 267),
               single ? 336
               : def  ? 358
                      : 248,
               COLOR_FLOWER);
        word(p, sys->name, cx, r.y + (def ? 484 : 512), single ? 82 : 86, ink, r.w - (single ? 118 : 106));
        if (def) timer(p, cx, r.y + (single ? 590 : 578), 100);
    } else if (r.w == 668) {
        emblem(p, b, def, r.x + (def ? 145 : 153), cy, def ? 198 : 142, COLOR_FLOWER);
        word(p, sys->name, r.x + 440, cy - (def ? 31 : 0), 68, ink, r.w - (def ? 338 : 324));
        if (def) timer(p, r.x + 440, cy + 49, 88);
    } else {
        emblem(p, b, def, cx, r.y + (def ? 104 : 123), def ? 151 : 125, COLOR_FLOWER);
        word(p, sys->name, cx, r.y + (def ? 222 : 243), 49, ink, r.w - 66);
        if (def) timer(p, cx, r.y + 278, 68);
    }
}

static BOOLEAN date_label(char *dst, UINTN cap, const char *s)
{
    static const char *const month[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    static const UINT8 days[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    for (; *s; s++) {
        UINT32 i = 0;
        while (i < 10 && ((i == 4 || i == 7) ? s[i] == '-' : s[i] >= '0' && s[i] <= '9')) i++;
        if (i != 10) continue;
        INT32 m = (s[5] - '0') * 10 + s[6] - '0', d = (s[8] - '0') * 10 + s[9] - '0';
        if (m < 1 || m > 12 || d < 1 || d > days[m - 1]) continue;
        append(dst, cap, month[m - 1]);
        append(dst, cap, " ");
        number(dst, cap, d);
        return TRUE;
    }
    return FALSE;
}

static VOID generation(Painter *p, const SHENG_UI_CARD *card, BOOLEAN hero)
{
    const SHENG_UI_SYSTEM *sys = &p->ui->boot_systems[p->ui->versions_system];
    const SHENG_BLS_ENTRY *e = card->entry_idx >= 0 ? &sys->entries[card->entry_idx] : NULL;
    char label[96] = "", date[16] = "";
    if (e && e->has_gen_num)
        number(label, sizeof(label), e->gen_num);
    else if (e)
        append(label, sizeof(label), e->version[0] ? e->version : e->title);
    if (hero) {
        UINT32 badge = MIST ? 0xFFFFFF : 0x10283F;
        emblem(p, brand(sys), TRUE, 418, 300, 302, PAPER);
        word(p, sys->name, 418, 525, 78, COLOR_SELECTEDINK, 562);
        pill(p, 257, 602, 322, 87, COLOR_ACCENT);
        mark(p, ICON_PLAY_ARROW, 309, 646, 43, badge);
        word(p, "Default", label[0] ? 400 : 443, 646, 34, badge, 128);
        word(p, label, 511, 646, 38, badge, 93);
        return;
    }
    if (!e) return;
    SHENG_RECT r = card->logical;
    INT32 cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    const char *sub = date;
    if (!date_label(date, sizeof(date), e->title) && !date_label(date, sizeof(date), e->version)) {
        const char *a = label, *b = e->version;
        while (*a && *a == *b) {
            a++;
            b++;
        }
        if (*a || *b) {
            for (const char *v = e->version; *v; v++)
                if (*v >= '0' && *v <= '9') {
                    sub = e->version;
                    break;
                }
        }
    }
    if (!*sub)
        word(p, label, cx, cy, 104, COLOR_INK, r.w - 50);
    else if (r.w == 668 && r.h == 326) {
        word(p, label, r.x + 194, cy, 100, COLOR_INK, 248);
        word(p, sub, r.x + 449, cy, 41, COLOR_ACCENT, 240);
    } else {
        word(p, label, cx, cy - 32, 104, COLOR_INK, r.w - 50);
        word(p, sub, cx, cy + 67, 39, COLOR_ACCENT, r.w - 50);
    }
}

static UINT32 tint(const SHENG_UI_STATE *ui) { return ui->pending == SHENG_POWER_OFF ? 0xFFAFA8 : 0xB6D9FF; }

static UINT32 surface(const SHENG_UI_STATE *ui)
{
    return ui->pending == SHENG_POWER_OFF ? 0x492B32 : 0x20344E;
}

static VOID draw_card(Painter *p, UINT32 i)
{
    const SHENG_UI_STATE *ui = p->ui;
    const SHENG_UI_CARD *c = &ui->cards[i];
    SHENG_RECT r = ui->card_rects[i];
    INT32 pad = ui->keyboard_focus && ui->selected == i ? scale(ui, 4) : 0;
    r.x -= p->band.x;
    r.y -= p->band.y;
    if (r.y + r.h + pad <= 0 || r.y - pad >= p->band.h || r.x + r.w + pad <= 0 || r.x - pad >= p->band.w)
        return;
    BOOLEAN system = i < ui->system_cards;
    BOOLEAN primary = ui->view == SHENG_VIEW_MAIN ? c->entry_idx == 0 : i == 0;
    UINT32 fill = system ? (primary ? COLOR_SELECTED : COLOR_STANDARD) : DOCK;
    if (c->action == SHENG_CARD_OPEN_CONFIRM) fill = COLOR_BAR;
    if (c->action == SHENG_CARD_CONFIRM) fill = tint(ui);
    SHENG_COLOR bg = rgb(fill);
    if ((INT32)i == ui->pressed_card) {
        UINT32 mix = 22 + ui->press_frame * 6;
        UINT32 target = (system && MIST) || c->action == SHENG_CARD_CONFIRM ? 0 : 255;
        bg.Red = (bg.Red * (256 - mix) + target * mix) >> 8;
        bg.Green = (bg.Green * (256 - mix) + target * mix) >> 8;
        bg.Blue = (bg.Blue * (256 - mix) + target * mix) >> 8;
    }
    sheng_surf_round_rect_radii(p->s, r.x - pad, r.y - pad, r.w + 2 * pad, r.h + 2 * pad,
                                scale(ui, c->radii[0]) + pad, scale(ui, c->radii[1]) + pad,
                                scale(ui, c->radii[2]) + pad, scale(ui, c->radii[3]) + pad, 2 * pad, bg,
                                rgb(MIST && system ? 0x4774AF : 0xFFF3AD));
    if (system) {
        if (ui->view == SHENG_VIEW_MAIN)
            system_card(p, c);
        else
            generation(p, c, i == 0);
    } else if (ui->view == SHENG_VIEW_CONFIRM) {
        BOOLEAN ok = c->action == SHENG_CARD_CONFIRM;
        UINT32 ink = ok ? surface(ui) : SOFT;
        mark(p, ok ? ICON_CHECK : ICON_CLOSE, ok ? 838 : 540, 768, ok ? 38 : 39, ink);
        word(p, ok ? "Confirm" : "Cancel", ok ? 940 : 640, 768, 34, ink, 174);
    } else if (c->action == SHENG_CARD_OPEN_CONFIRM) {
        INT32 j = c->entry_idx, x = c->logical.x;
        UINT32 ink = j == SHENG_POWER_OFF ? COLOR_DANGER : 0xB6D9FF;
        INT32 offset = muldiv(measure(actions[j]), 15, FONT_UNITS);
        mark(p, icons[j], x + 116 - offset, 868, 41, ink);
        word(p, actions[j], x + 151, 868, 30, ink, 154);
    } else if (c->action == SHENG_CARD_BACK_TO_MAIN) {
        mark(p, ICON_ARROW_BACK, 160, 868, 49, SOFT);
    } else {
        BOOLEAN prev = c->action == SHENG_CARD_PREV_GEN_PAGE || c->action == SHENG_CARD_PREV_SYSTEM_PAGE;
        mark(p, prev ? ICON_CHEVRON_LEFT : ICON_CHEVRON_RIGHT, c->logical.x + c->logical.w / 2, 868,
             ui->view == SHENG_VIEW_MAIN ? 55 : 53, SOFT);
    }
}

static VOID page_controls(Painter *p)
{
    const SHENG_UI_STATE *ui = p->ui;
    BOOLEAN home = ui->view == SHENG_VIEW_MAIN;
    INT32 pages = home ? ui->system_pages : ui->gen_total_pages;
    INT32 page = home ? ui->system_page : ui->gen_page;
    if (pages <= 1) return;
    for (INT32 dir = -1; dir <= 1; dir += 2) {
        if (page + dir >= 0 && page + dir < pages) continue;
        INT32 x = home ? 762 + dir * 620 : 1106 + dir * 215, w = home ? 116 : 124;
        pill(p, x - w / 2, 818, w, 100, DOCK);
        mark(p, dir < 0 ? ICON_CHEVRON_LEFT : ICON_CHEVRON_RIGHT, x, 868, home ? 55 : 53, 0x607B97);
    }
    if (home) {
        INT32 step = smaller(44, 244 / pages);
        for (INT32 i = 0; i < pages; i++) {
            INT32 x = 762 + (2 * i - pages + 1) * step / 2, d = i == page ? (step * 4 + 2) / 5 : 12;
            pill(p, x - d / 2, 785, d, 12, i == page ? SOFT : 0x516880);
        }
    } else {
        char label[20] = "";
        number(label, sizeof(label), page + 1);
        append(label, sizeof(label), " / ");
        number(label, sizeof(label), pages);
        word(p, label, 1106, 868, 40, SOFT, 270);
    }
}

static VOID launch(Painter *p, const SHENG_UI_SYSTEM *sys, INT32 entry)
{
    const Brand *b = brand(sys);
    BOOLEAN nix = b->icon == ICON_NIXOS;
    mark(p, ICON_BLOOM, 762, 425, 348, nix ? PAPER : b->base);
    if (nix)
        flake(p, 762, 425, 219);
    else
        mark(p, b->icon, 762, 425, muldiv(b->size, 348 * 59, 10000), b->ink);
    word(p, sys->name, 762, 666, 74, nix ? 0xEBF4FF : b->base, 670);
    if (entry >= 0 && sys->entries[entry].has_gen_num) {
        char label[40] = "Generation ";
        number(label, sizeof(label), sys->entries[entry].gen_num);
        word(p, label, 762, 755, 32, nix ? ICE : b->base, 530);
    }
    pill(p, 706, 833, 50, 16, b->base);
    pill(p, 769, 833, 18, 16, nix ? BLUE : b->base);
    pill(p, 800, 833, 18, 16, b->base);
}

static VOID compose(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, SHENG_RECT area, const SHENG_UI_SYSTEM *boot,
                    INT32 entry)
{
    for (INT32 y = 0; y < area.h; y += STRIP_HEIGHT) {
        SHENG_RECT band = {area.x, area.y + y, area.w, (INT32)smaller(STRIP_HEIGHT, area.h - y)};
        if (!sheng_gfx_begin_region(gfx, band.w, band.h, rgb(boot ? 0 : BG))) return;
        Painter painter = {&gfx->surface, ui, band}, *p = &painter;
        if (boot)
            launch(p, boot, entry);
        else {
            if (ui->view == SHENG_VIEW_CONFIRM) {
                char label[20] = "";
                append(label, sizeof(label), actions[ui->pending]);
                append(label, sizeof(label), "?");
                mark(p, ICON_BLOOM, 762, 327, 268, tint(ui));
                mark(p, icons[ui->pending], 762, 327, 141, surface(ui));
                word(p, label, 762, 558, 77, 0xECF3FF, 1040);
            } else {
                if (ui->view == SHENG_VIEW_MAIN && !ui->system_count)
                    word(p, "No boot entries", 762, 428, 58, COLOR_INK, 1000);
                page_controls(p);
            }
            for (UINT32 i = 0; i < ui->card_count; i++) draw_card(p, i);
            word(p, ui->status_msg, 762, 970, 31, ui->status_is_error ? COLOR_DANGER : SOFT, 1430);
        }
        sheng_gfx_commit_region(gfx, band.x, band.y);
    }
}

VOID sheng_ui_draw_full(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    sheng_gfx_fill_screen(gfx, rgb(BG));
    compose(gfx, ui, ui->canvas, NULL, -1);
}

VOID sheng_ui_draw_launch(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, const SHENG_UI_SYSTEM *system,
                          INT32 entry)
{
    sheng_gfx_fill_screen(gfx, rgb(0));
    compose(gfx, ui, ui->canvas, system, entry);
}

VOID sheng_ui_draw_focus(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx)
{
    if (idx >= ui->card_count) return;
    SHENG_RECT r = ui->card_rects[idx];
    INT32 pad = scale(ui, 4);
    compose(gfx, ui, (SHENG_RECT){r.x - pad, r.y - pad, r.w + 2 * pad, r.h + 2 * pad}, NULL, -1);
}

VOID sheng_ui_draw_touch(SHENG_GFX *gfx, const SHENG_UI_STATE *ui, UINT32 idx)
{
    sheng_ui_draw_focus(gfx, ui, idx);
}

VOID sheng_ui_draw_timer(SHENG_GFX *gfx, const SHENG_UI_STATE *ui) { compose(gfx, ui, ui->timer, NULL, -1); }

VOID sheng_ui_draw_footer(SHENG_GFX *gfx, const SHENG_UI_STATE *ui)
{
    compose(gfx, ui, ui->footer, NULL, -1);
}
