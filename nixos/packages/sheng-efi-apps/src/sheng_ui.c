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
    ui->narrow = w < 740 || w * 10ULL < h * 12ULL;
    UINT32 cw = smaller(w, 3048);
    if (!ui->narrow) cw = smaller(cw, (UINT32)((UINT64)h * 1000 / 666));
    UINT32 ch = smaller(h, ui->narrow ? cw * 3 / 2 : cw * 666 / 1000);
    ui->canvas = (SHENG_RECT){(INT32)(w - cw)/2, (INT32)(h - ch)/2, (INT32)cw, (INT32)ch};
    ui->display = cw >= 2500 ? SHENG_FONT_POSTER :
                  cw >= 1400 ? SHENG_FONT_DISPLAY :
                  cw >= 700 ? SHENG_FONT_MEDIUM_DISPLAY : SHENG_FONT_TITLE;
    ui->heading = cw >= 2200 ? SHENG_FONT_DISPLAY :
                  cw >= 1400 ? SHENG_FONT_MEDIUM_DISPLAY : SHENG_FONT_BODY;
    ui->body = cw >= 2300 ? SHENG_FONT_TITLE :
               cw >= 1600 ? SHENG_FONT_BODY :
               cw >= 1050 ? SHENG_FONT_COMPACT_TITLE : SHENG_FONT_CAPTION;
    ui->small = cw >= 2200 ? SHENG_FONT_BODY :
                cw >= 1400 ? SHENG_FONT_COMPACT_TITLE :
                cw >= 900 ? SHENG_FONT_CAPTION : SHENG_FONT_MICRO;
    ui->per_page = ui->narrow ? 3U : SHENG_UI_GEN_PER_PAGE;
    ui->identity = box(ui, 56, 34, 590, 54);
    ui->divider = box(ui, 56, 571, 888, 1);
    ui->divider.h = cw >= 1800 ? 2 : 1;
    ui->footer = ui->narrow ? box(ui, 56, 614, 888, 39) : box(ui, 388, 583, 556, 51);
    ui->art = ui->narrow ? box(ui, 560, 126, 383, 239) : box(ui, 516, 121, 428, 428);
    INT32 side = (INT32)smaller((UINT32)ui->art.w, (UINT32)ui->art.h);
    ui->art.x += (ui->art.w - side)/2;
    ui->art.y += (ui->art.h - side)/2;
    ui->art.w = ui->art.h = side;
}

static VOID add(SHENG_UI_STATE *ui, SHENG_CARD_ACTION action, INT32 entry, SHENG_RECT bounds)
{
    UINT32 i = ui->card_count++;
    ui->cards[i] = (SHENG_UI_CARD){action, entry};
    ui->card_rects[i] = bounds;
}

static SHENG_RECT launch_box(const SHENG_UI_STATE *ui)
{
    if (ui->narrow && ui->view == SHENG_VIEW_GENERATIONS) return box(ui, 56, 289, 470, 62);
    if (ui->view == SHENG_VIEW_GENERATIONS) return box(ui, 56, 464, 245, 66);
    return ui->narrow ? box(ui, 56, 378, 504, 77) : box(ui, 56, 395, 229, 65);
}

VOID sheng_ui_build_cards(SHENG_UI_STATE *ui, const SHENG_BLS_CATALOG *cat)
{
    ui->catalog = cat;
    ui->card_count = 0;
    ui->gen_total_pages = cat->nixos_count ? (cat->nixos_count + ui->per_page - 1)/ui->per_page : 1;
    if (ui->gen_page >= ui->gen_total_pages) ui->gen_page = 0;
    ui->detail = box(ui, 56, 180, 451, 205);
    SHENG_RECT top_link = box(ui, ui->narrow ? 655 : 768, 31, ui->narrow ? 289 : 176, 60);

    if (ui->view == SHENG_VIEW_MAIN) {
        if (ui->narrow) ui->detail = box(ui, 56, 123, 504, 245);
        add(ui, ui->android ? SHENG_CARD_BOOT_ANDROID_A : SHENG_CARD_BOOT_DEFAULT_NIXOS,
            cat->default_nixos_idx, launch_box(ui));
        add(ui, SHENG_CARD_SWITCH_SYSTEM, -1, ui->narrow ? box(ui, 56, 463, 720, 69)
                                                         : box(ui, 56, 472, 305, 59));
        add(ui, SHENG_CARD_OPEN_GENERATIONS, -1,
            ui->narrow ? box(ui, 56, 544, 560, 61) : box(ui, 56, 583, 285, 51));
        add(ui, SHENG_CARD_OPEN_TOOLS, -1, top_link);
    } else if (ui->view == SHENG_VIEW_GENERATIONS) {
        UINT32 first = ui->gen_page * ui->per_page;
        UINT32 count = smaller(cat->nixos_count - first, ui->per_page);
        if (ui->gen_entry < first || ui->gen_entry >= first + count) ui->gen_entry = first;
        ui->detail = ui->narrow ? box(ui, 56, 97, 888, 180) : box(ui, 56, 132, 420, 320);
        ui->index_heading = ui->narrow ? box(ui, 556, 290, 388, 60) : box(ui, 532, 116, 412, 43);
        if (count) add(ui, SHENG_CARD_BOOT_NIXOS_ENTRY, (INT32)ui->gen_entry, launch_box(ui));
        for (UINT32 i = 0; i < count; i++) {
            SHENG_RECT r = ui->narrow ? box(ui, 56, 359 + (INT32)i*61, 888, 61)
                                      : box(ui, 520, 166 + (INT32)i*65, 424, 65);
            add(ui, SHENG_CARD_SELECT_ENTRY, (INT32)(first + i), r);
        }
        if (ui->gen_total_pages > 1) {
            add(ui, SHENG_CARD_NEXT_GEN_PAGE, -1, ui->narrow ? box(ui, 475, 551, 469, 58)
                                                            : box(ui, 667, 501, 277, 57));
        }
        add(ui, SHENG_CARD_BACK_TO_MAIN, -1, top_link);
    } else {
        ui->detail = ui->narrow ? box(ui, 56, 147, 888, 137) : box(ui, 56, 199, 450, 161);
        if (!ui->nested_mode) {
            add(ui, SHENG_CARD_UBOOT_MENU, -1, ui->narrow ? box(ui, 56, 310, 888, 81)
                                                           : box(ui, 540, 216, 400, 79));
        }
        add(ui, SHENG_CARD_REBOOT, -1, ui->narrow ? box(ui, 56, 410, 888, 81)
                                                 : box(ui, 540, 310, 400, 79));
        add(ui, SHENG_CARD_BACK_TO_MAIN, -1, top_link);
    }
    if (ui->selected >= ui->card_count) ui->selected = 0;
}

UINT32 sheng_ui_required_scratch_pixels(const SHENG_UI_STATE *ui)
{
    /* 所有控件都在 900×82 的逻辑区域内；长详情按带合成。 */
    SHENG_RECT bounds = box(ui, 0, 0, 900, 82);
    UINT32 h = bounds.h + 1U;
    if (h < 96U) h = 96U;
    UINT32 pixels = (bounds.w + 1U) * h;
    UINT32 art = sheng_art_scratch_pixels((UINT32)ui->art.w);
    return pixels > art ? pixels : art;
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

static SHENG_COLOR accent(const SHENG_UI_STATE *ui)
{
    return ui->view == SHENG_VIEW_MAIN && ui->android ? MD_TERTIARY : MD_PRIMARY;
}

static VOID draw_identity(SHENG_GFX *g, const SHENG_UI_STATE *ui)
{
    SHENG_RECT r = ui->identity;
    if (!begin(g, r)) return;
    const char *name = ui->view == SHENG_VIEW_GENERATIONS ? "NixOS   /   Generations" :
                       ui->narrow ? "Xiaomi Pad 6S Pro" : "Xiaomi Pad 6S Pro 12.4";
    INT32 height = (INT32)SHENG_FONT_BANKS[ui->small].px_size;
    INT32 width = height * 8 / 5;
    INT32 x = ui->narrow ? 0 : width + height * 2 / 3;
    if (!ui->narrow) {
        if (ui->view == SHENG_VIEW_GENERATIONS) {
            glyph(&g->surface, 0, (r.h-width)/2, width, SHENG_ICON_GENERATIONS, MD_ON_VARIANT);
        } else {
            sheng_surf_round_rect(&g->surface, 0, (r.h-height)/2, width, height,
                height/4, height/10 + 1, MD_SURFACE, MD_ON_VARIANT);
        }
    }
    text(&g->surface, x, 0, r.w-x, r.h, name, fit(ui->small, name, r.w-x, r.h), MD_ON_SURFACE);
    commit(g, r);
}

/* 长 BLS 标题可以含任意 UTF-8，折行只在完整字符之间断开。 */
static INT32 wrap(SHENG_SURFACE *s, INT32 y, INT32 w, INT32 h, const char *str,
                 SHENG_FONT_ID f, SHENG_COLOR color)
{
    INT32 line = SHENG_FONT_BANKS[f].line_height;
    if (line > h) line = h;
    while (*str && line > 0 && h >= line) {
        if (h < 2 * line || (INT32)sheng_font_measure(f, str, 0) <= w) {
            text(s, 0, y, w, line, str, f, color);
            return y + line;
        }
        char buf[112];
        UINTN end = 0, space = 0;
        while (str[end] && end < sizeof(buf)-1) {
            UINTN next = end + 1;
            while (((UINT8)str[next] & 0xc0U) == 0x80U) next++;
            if (next >= sizeof(buf)) break;
            for (UINTN i = end; i < next; i++) buf[i] = str[i];
            buf[next] = '\0';
            if ((INT32)sheng_font_measure(f, buf, 0) > w) break;
            end = next;
            if (str[end] == ' ') space = end;
        }
        if (space) end = space;
        if (!end) return y;
        buf[end] = '\0';
        text(s, 0, y, w, line, buf, f, color);
        str += end;
        while (*str == ' ') str++;
        y += line;
        h -= line;
    }
    return y;
}

static VOID detail_band(SHENG_SURFACE *s, const SHENG_UI_STATE *ui, INT32 band_y)
{
    SHENG_RECT r = ui->detail;
    char value[96] = "";
    const char *title, *context, *meta;
    const SHENG_BLS_CATALOG *cat = ui->catalog;
    if (ui->view == SHENG_VIEW_MAIN) {
        title = ui->android ? "Android" : "NixOS";
        context = ui->android ? "Slot A" : "Default system";
        if (ui->android) {
            meta = ui->nested_mode ? "On next reboot" : "Direct boot";
        } else if (cat->default_nixos_idx >= 0 && (UINT32)cat->default_nixos_idx < cat->nixos_count) {
            const SHENG_BLS_ENTRY *e = &cat->nixos_entries[cat->default_nixos_idx];
            if (e->has_gen_num) {
                append(value, sizeof(value), "Generation ");
                number(value, sizeof(value), e->gen_num);
                meta = value;
            } else meta = e->title;
        } else meta = "systemd-boot default";
        text(s, 0, -band_y, r.w, r.h/5, context, ui->small, accent(ui));
        text(s, 0, r.h/5 - band_y, r.w, r.h/2, title,
             fit(ui->display, title, r.w, r.h/2), MD_ON_SURFACE);
        text(s, 0, r.h*3/4 - band_y, r.w, r.h/4, meta, ui->body, MD_ON_VARIANT);
    } else if (ui->view == SHENG_VIEW_GENERATIONS && cat->nixos_count) {
        const SHENG_BLS_ENTRY *e = &cat->nixos_entries[ui->gen_entry];
        if (e->has_gen_num) number(value, sizeof(value), e->gen_num);
        else append(value, sizeof(value), "Base");
        char context_line[64] = "";
        append(context_line, sizeof(context_line), e->has_gen_num ? "Generation" : "System entry");
        if (ui->narrow) {
            append(context_line, sizeof(context_line), " ");
            append(context_line, sizeof(context_line), value);
        }
        if (e->is_default) append(context_line, sizeof(context_line), "   ·   Default");
        INT32 caption_h = SHENG_FONT_BANKS[ui->small].line_height;
        text(s, 0, -band_y, r.w, caption_h, context_line, ui->small, MD_PRIMARY);
        INT32 y = caption_h;
        if (!ui->narrow) {
            INT32 number_h = r.h * 42 / 100;
            text(s, 0, y - band_y, r.w, number_h, value, fit(ui->display, value, r.w, number_h), MD_ON_SURFACE);
            y += number_h;
        }
        INT32 meta_h = caption_h;
        /* 当默认生成的标题仅重复编号时，详情直接展示版本及文件。 */
        char standard[64] = "NixOS Generation ";
        append(standard, sizeof(standard), value);
        UINTN n = 0;
        while (standard[n] && standard[n] == e->title[n]) n++;
        if (standard[n] != e->title[n] || !e->has_gen_num) {
            INT32 available = r.h - y - meta_h;
            y = band_y + wrap(s, y - band_y, r.w, available, e->title, ui->small, MD_ON_SURFACE);
        }
        if (e->version[0] && r.h-y >= 2*meta_h) {
            char version[88] = "Version ";
            append(version, sizeof(version), e->version);
            text(s, 0, y - band_y, r.w, meta_h, version, ui->small, MD_ON_SURFACE);
            y += meta_h;
        }
        text(s, 0, y - band_y, r.w, meta_h, e->filename, ui->small, MD_ON_VARIANT);
    } else {
        title = ui->view == SHENG_VIEW_TOOLS ? "Boot tools" : "No entries";
        text(s, 0, -band_y, r.w, r.h, title,
             fit(ui->heading, title, r.w, r.h), MD_ON_SURFACE);
    }
}

static VOID draw_detail(SHENG_GFX *g, const SHENG_UI_STATE *ui)
{
    const SHENG_RECT r = ui->detail;
    for (INT32 y = 0; y < r.h; y += 96) {
        SHENG_RECT band = {r.x, r.y + y, r.w, (INT32)smaller(96, (UINT32)(r.h-y))};
        if (!begin(g, band)) return;
        detail_band(&g->surface, ui, y);
        commit(g, band);
    }
}

static VOID index_heading(SHENG_GFX *g, const SHENG_UI_STATE *ui)
{
    SHENG_RECT r = ui->index_heading;
    if (!begin(g, r)) return;
    char title[48] = "";
    if (ui->gen_total_pages > 1) {
        append(title, sizeof(title), "Page ");
        number(title, sizeof(title), ui->gen_page+1);
        append(title, sizeof(title), " / ");
        number(title, sizeof(title), ui->gen_total_pages);
    } else {
        number(title, sizeof(title), ui->catalog->nixos_count);
        append(title, sizeof(title), ui->catalog->nixos_count == 1 ? " entry" : " entries");
    }
    text(&g->surface, 0, 0, r.w, r.h, title, ui->small, MD_ON_VARIANT);
    commit(g, r);
}

static const char *action_label(const SHENG_UI_STATE *ui, SHENG_CARD_ACTION action)
{
    switch (action) {
    case SHENG_CARD_BOOT_DEFAULT_NIXOS:
    case SHENG_CARD_BOOT_ANDROID_A:
        if (ui->narrow) return "Start";
        return ui->countdown_active ? "Start now" : "Start system";
    case SHENG_CARD_SWITCH_SYSTEM: return ui->android ? "Switch to NixOS" : "Switch to Android";
    case SHENG_CARD_OPEN_TOOLS: return "Boot tools";
    case SHENG_CARD_OPEN_GENERATIONS: return "Generations";
    case SHENG_CARD_BACK_TO_MAIN: return "Back";
    case SHENG_CARD_REBOOT: return "Restart";
    case SHENG_CARD_UBOOT_MENU: return "U-Boot menu";
    case SHENG_CARD_NEXT_GEN_PAGE: return "Next page";
    case SHENG_CARD_BOOT_NIXOS_ENTRY: return ui->narrow ? "Start entry" : "Start this entry";
    default: return "";
    }
}

static VOID draw_action(SHENG_SURFACE *s, const SHENG_UI_STATE *ui, UINT32 i)
{
    SHENG_CARD_ACTION a = ui->cards[i].action;
    INT32 w = (INT32)s->width, h = (INT32)s->height;
    INT32 ring = h >= 110 ? 5 : 2;
    BOOLEAN focus = i == ui->selected && ui->keyboard_focus;
    BOOLEAN press = i == ui->selected && ui->pressed;
    BOOLEAN launch = a == SHENG_CARD_BOOT_ANDROID_A || a == SHENG_CARD_BOOT_DEFAULT_NIXOS ||
                     a == SHENG_CARD_BOOT_NIXOS_ENTRY;
    BOOLEAN entry = a == SHENG_CARD_SELECT_ENTRY;
    BOOLEAN pick = entry && ui->gen_entry == (UINT32)ui->cards[i].entry_idx;
    BOOLEAN tool = a == SHENG_CARD_REBOOT || a == SHENG_CARD_UBOOT_MENU;
    SHENG_COLOR fill = launch ? accent(ui) : pick || tool ? MD_CONTAINER : MD_SURFACE;
    SHENG_COLOR fg = launch ? (ui->android && ui->view == SHENG_VIEW_MAIN ? MD_ON_TERTIARY : MD_ON_PRIMARY)
                            : MD_ON_SURFACE;
    if (press) fill = launch ? MD_ON_VARIANT : MD_CONTAINER_HIGH;
    INT32 rad = launch ? h/2 : h/4;
    INT32 inset = focus ? 2*ring : press ? ring : 0;
    if (focus) sheng_surf_round_rect(s, 0, 0, w, h, rad, ring, MD_SURFACE, accent(ui));
    if (launch || pick || tool || press) {
        sheng_surf_round_rect(s, inset, inset, w-2*inset, h-2*inset, rad-inset, 0, fill, fill);
    }

    if (entry) {
        const SHENG_BLS_ENTRY *e = &ui->catalog->nixos_entries[ui->cards[i].entry_idx];
        INT32 cx = h/2, r = h/10;
        /* 每行负责自己的轴段，局部重绘不会抹掉邻行的时间线。 */
        INT32 first_y = (UINT32)ui->cards[i].entry_idx % ui->per_page == 0 ? h/2 : 0;
        UINT32 next = (UINT32)ui->cards[i].entry_idx + 1;
        INT32 last_y = next == ui->catalog->nixos_count || next % ui->per_page == 0 ? h/2 : h;
        sheng_surf_fill_rect(s, cx-ring/2, first_y, ring, last_y-first_y, MD_OUTLINE);
        sheng_surf_circle(s, cx, h/2, r, pick ? MD_PRIMARY : MD_OUTLINE);
        if (!pick) sheng_surf_circle(s, cx, h/2, r-ring > 0 ? r-ring : 1, fill);
        INT32 x = h * 9 / 10;
        INT32 right = w - h/4;
        if (e->is_default) {
            INT32 badge = (INT32)sheng_font_measure(ui->small, "Default", 0);
            right -= badge;
            text(s, right, 0, badge+1, h, "Default", ui->small, MD_PRIMARY);
            right -= h/4;
        }
        char gen[48] = "Generation ";
        if (e->has_gen_num) number(gen, sizeof(gen), e->gen_num);
        const char *name = e->has_gen_num ? gen : e->title;
        text(s, x, 0, right-x, h, name, ui->body, fg);
        return;
    }

    const char *title = action_label(ui, a);
    INT32 pad = launch ? h/3 : tool ? h/3 : 3*ring;
    INT32 right = w-pad;
    const UINT8 *icon = NULL;
    if (a == SHENG_CARD_OPEN_GENERATIONS) icon = SHENG_ICON_GENERATIONS;
    if (a == SHENG_CARD_BACK_TO_MAIN) icon = SHENG_ICON_BACK;
    if (tool) icon = a == SHENG_CARD_REBOOT ? SHENG_ICON_REBOOT : SHENG_ICON_UBOOT;
    INT32 icon_size = (INT32)smaller((UINT32)(h/2), SHENG_FONT_BANKS[ui->body].px_size);
    if (icon) {
        glyph(s, pad, (h-icon_size)/2, icon_size, icon, MD_ON_VARIANT);
        pad += icon_size + h/5;
    }
    if (a == SHENG_CARD_SWITCH_SYSTEM) {
        glyph(s, pad, h/2-icon_size*3/5, icon_size*3/4, SHENG_ICON_FORWARD, accent(ui));
        glyph(s, pad, h/2, icon_size*3/4, SHENG_ICON_BACK, accent(ui));
        pad += icon_size + h/6;
    }
    if (a == SHENG_CARD_OPEN_TOOLS) {
        INT32 tw = (INT32)sheng_font_measure(ui->small, title, 0);
        INT32 dot = h >= 100 ? 6 : 2;
        INT32 dots_w = dot * 10;
        if (w >= tw + dots_w + h/5 + 2*pad) {
            pad = right - tw - dots_w - h/5;
            for (INT32 j = 0; j < 3; j++) {
                sheng_surf_circle(s, pad + dot*(1+3*j), h/2, dot, MD_ON_VARIANT);
            }
            pad = right - tw;
        } else if (tw < right-pad) {
            pad = right-tw;
        }
    }
    if (launch && ui->countdown_active && ui->view == SHENG_VIEW_MAIN) {
        char time[20] = "";
        append(time, sizeof(time), ui->narrow ? "Auto " : "Auto in ");
        number(time, sizeof(time), ui->countdown_secs);
        append(time, sizeof(time), "s");
        INT32 tw = (INT32)sheng_font_measure(ui->small, time, 0);
        right -= tw;
        text(s, right, 0, tw+1, h, time, ui->small, fg);
        right -= h/5;
        sheng_surf_fill_rect(s, right, h/3, ring, h/3, fg);
        right -= h/5;
    } else if (launch || a == SHENG_CARD_NEXT_GEN_PAGE) {
        right -= icon_size;
        glyph(s, right, (h-icon_size)/2, icon_size, SHENG_ICON_FORWARD, fg);
        right -= h/6;
    }
    SHENG_FONT_ID font = a == SHENG_CARD_OPEN_TOOLS || a == SHENG_CARD_BACK_TO_MAIN ||
                         a == SHENG_CARD_NEXT_GEN_PAGE ? ui->small : ui->body;
    text(s, pad, 0, right-pad, h, title, fit(font, title, right-pad, h), fg);
}

VOID sheng_ui_draw_card(SHENG_GFX *g, const SHENG_UI_STATE *ui, UINT32 i)
{
    if (i >= ui->card_count) return;
    SHENG_RECT r = ui->card_rects[i];
    if (!begin(g, r)) return;
    draw_action(&g->surface, ui, i);
    commit(g, r);
}

VOID sheng_ui_draw_footer(SHENG_GFX *g, const SHENG_UI_STATE *ui)
{
    SHENG_RECT r = ui->footer;
    if (!begin(g, r)) return;
    const char *hint = "Volume +/-   Navigate     \xC2\xB7     Power   Confirm";
    if (ui->narrow) hint = "Vol +/-   Move     \xC2\xB7     Power   Confirm";
    if (ui->status_msg[0]) {
        SHENG_COLOR ink = ui->status_is_error ? MD_ON_ERROR_CONTAINER : MD_ON_SURFACE;
        if (ui->status_is_error) {
            sheng_surf_fill_rect(&g->surface, 0, 0, r.w, r.h, MD_ERROR_CONTAINER);
        }
        wrap(&g->surface, 0, r.w, r.h, ui->status_msg, ui->small, ink);
    } else {
        SHENG_FONT_ID f = fit(ui->small, hint, r.w, r.h);
        INT32 width = (INT32)sheng_font_measure(f, hint, 0);
        text(&g->surface, r.w > width ? r.w-width : 0, 0, r.w, r.h, hint, f, MD_ON_VARIANT);
    }
    commit(g, r);
}

VOID sheng_ui_draw_stage(SHENG_GFX *g, const SHENG_UI_STATE *ui)
{
    draw_detail(g, ui);
    if (ui->view == SHENG_VIEW_MAIN) sheng_art_draw(g, &ui->art, ui->android);
    if (ui->view == SHENG_VIEW_GENERATIONS && ui->catalog->nixos_count) index_heading(g, ui);
    for (UINT32 i = 0; i < ui->card_count; i++) sheng_ui_draw_card(g, ui, i);
}

VOID sheng_ui_draw_full(SHENG_GFX *g, const SHENG_UI_STATE *ui)
{
    sheng_gfx_fill_screen(g, MD_SURFACE);
    draw_identity(g, ui);
    if (!ui->narrow) {
        SHENG_RECT r = ui->divider;
        g->fill_fn(g->backend_ctx, MD_OUTLINE, r.x, r.y, r.w, r.h);
    }
    sheng_ui_draw_stage(g, ui);
    sheng_ui_draw_footer(g, ui);
}
