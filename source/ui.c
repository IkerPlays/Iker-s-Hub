#include "ui.h"
#include "audio.h"
#include "i18n.h"

#include <time.h>

#define ROWS 6
#define ROW_H 30
#define LIST_Y 26
#define TAB_Y 212

#define BG_LIGHT   (g_theme->bgLight)
#define BG_DARK    (g_theme->bgDark)
#define BTN_LIGHT  (g_theme->btnLight)
#define BTN_DARK   (g_theme->btnDark)
#define BTN_EDGE   (g_theme->btnEdge)
#define BTN_SHADOW (g_theme->btnShadow)
#define TAB_COLOR  (g_theme->tab)
#define DOT_COLOR  (g_theme->dot)

static C3D_RenderTarget *topTarget, *bottomTarget;
static C2D_TextBuf textBuf, measureBuf;
static bool cancelRequested, cancelArmed;
static u64 lastDraw, progressStart;
static uint64_t progressLast;
static u8 battery = 5;   /* the console's own five steps */
static u8 percent;       /* from the MCU, when it answers */
static bool mcu, percentKnown;
static u64 batteryRead;
static void (*activityText)(char *out, size_t size);
static char toast[96];
static u64 toastUntil;
static uint32_t frameNumber;

void ui_init(void)
{
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS * 2);
    C2D_Prepare();
    topTarget = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    bottomTarget = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    textBuf = C2D_TextBufNew(8192);
    measureBuf = C2D_TextBufNew(2048);
    ptmuInit();
    mcu = R_SUCCEEDED(mcuHwcInit());
}

void ui_exit(void)
{
    if (mcu) mcuHwcExit();
    ptmuExit();
    C2D_TextBufDelete(textBuf);
    C2D_TextBufDelete(measureBuf);
    C2D_Fini();
    C3D_Fini();
}

void ui_begin(void)
{
    if (!aptMainLoop()) g_quit = true;
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TextBufClear(textBuf);
    frameNumber++;
}

uint32_t ui_frame(void) { return frameNumber; }

void ui_set_activity(void (*activity)(char *out, size_t size)) { activityText = activity; }

void ui_toast(const char *text)
{
    snprintf(toast, sizeof(toast), "%s", text);
    toastUntil = osGetTime() + 4000;
    audio_sfx(SFX_DONE);
}

void ui_end(void) { C3D_FrameEnd(0); }

/* ---- shapes and text ---- */

void ui_rect(float x, float y, float w, float h, u32 color)
{
    C2D_DrawRectSolid(x, y, 0.5f, w, h, color);
}

void ui_round(float x, float y, float w, float h, float r, u32 color)
{
    ui_rect(x + r, y, w - 2 * r, h, color);
    ui_rect(x, y + r, w, h - 2 * r, color);
    C2D_DrawCircleSolid(x + r, y + r, 0.5f, r, color);
    C2D_DrawCircleSolid(x + w - r, y + r, 0.5f, r, color);
    C2D_DrawCircleSolid(x + r, y + h - r, 0.5f, r, color);
    C2D_DrawCircleSolid(x + w - r, y + h - r, 0.5f, r, color);
}

static void gradient(float x, float y, float w, float h, u32 top, u32 bottom)
{
    C2D_DrawRectangle(x, y, 0.5f, w, h, top, top, bottom, bottom);
}

static void draw(float x, float y, float scale, u32 flags, u32 color, const char *s)
{
    C2D_Text text;
    if (!s || !*s) return;
    C2D_TextParse(&text, textBuf, s);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor | flags, x, y, 0.5f, scale, scale, color);
}

void ui_text(float x, float y, float scale, u32 color, const char *s)
{
    draw(x, y, scale, 0, color, s);
}

void ui_text_center(float cx, float y, float scale, u32 color, const char *s)
{
    draw(cx, y, scale, C2D_AlignCenter, color, s);
}

float ui_text_width(const char *s, float scale)
{
    C2D_Text text;
    float w = 0, h = 0;
    if (!s || !*s) return 0;
    C2D_TextBufClear(measureBuf);
    C2D_TextParse(&text, measureBuf, s);
    C2D_TextGetDimensions(&text, scale, scale, &w, &h);
    return w;
}

void ui_text_right(float x, float y, float scale, u32 color, const char *s)
{
    ui_text(x - ui_text_width(s, scale), y, scale, color, s);
}

/* Writes s, shortened with "..." if needed, into out. */
static void fit(const char *s, float maxw, float scale, char *out, size_t size)
{
    snprintf(out, size - 4, "%s", s);
    size_t len = strlen(out);
    /* never leave half of a UTF-8 character behind */
    while (len && ((unsigned char)out[len - 1] & 0x80)) {
        size_t i = len - 1;
        while (i && ((unsigned char)out[i] & 0xC0) == 0x80) i--;
        unsigned char lead = (unsigned char)out[i];
        size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
        if (len - i >= need) break;
        len = i;
        out[len] = 0;
    }
    if (strlen(s) == len && ui_text_width(out, scale) <= maxw) return;
    for (;;) {
        strcpy(out + len, "...");
        if (!len || ui_text_width(out, scale) <= maxw) return;
        do {
            len--;
        } while (len && ((unsigned char)out[len] & 0xC0) == 0x80);
    }
}

void ui_text_fit(float x, float y, float maxw, float scale, u32 color, const char *s)
{
    char out[304];
    if (!s) return;
    fit(s, maxw, scale, out, sizeof(out));
    ui_text(x, y, scale, color, out);
}

static void text_fit_center(float cx, float y, float maxw, float scale, u32 color, const char *s)
{
    char out[304];
    if (!s) return;
    fit(s, maxw, scale, out, sizeof(out));
    ui_text_center(cx, y, scale, color, out);
}

void ui_text_wrap(float x, float y, float maxw, float scale, u32 color, const char *s)
{
    C2D_Text text;
    if (!s || !*s) return;
    C2D_TextParse(&text, textBuf, s);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor | C2D_WordWrap, x, y, 0.5f, scale, scale, color, (double)maxw);
}

/* ---- decoration ---- */

static void background(float width)
{
    C2D_TargetClear(width > 320 ? topTarget : bottomTarget, BG_LIGHT);
    C2D_SceneBegin(width > 320 ? topTarget : bottomTarget);
    gradient(0, 0, width, 240, BG_LIGHT, BG_DARK);
    /* soft bubbles in the corners */
    /* faint on the dark theme */
    u32 bubble = C2D_Color32(0xff, 0xff, 0xff, (g_theme->bgLight & 0xff) < 0x80 ? 0x0c : 0x38);
    C2D_DrawCircleSolid(width - 18, 206, 0.5f, 46, bubble);
    C2D_DrawCircleSolid(width - 70, 232, 0.5f, 22, bubble);
    C2D_DrawCircleSolid(16, 52, 0.5f, 28, bubble);
}

static void status_bar(void)
{
    int strength = osGetWifiStrength();
    for (int i = 0; i < 3; i++)
        ui_rect(5 + i * 5, 11 - i * 3, 4, 4 + i * 3, i < strength ? COL_BLUE : DOT_COLOR);
    ui_round(24, 3, 70, 12, 5, strength ? COL_BLUE : TAB_COLOR);
    text_fit_center(59, 2, 66, 0.38f, COL_WHITE, tr(strength ? STR_ONLINE_STATE : STR_OFFLINE_STATE));

    char doing[120] = "";
    if (toast[0] && osGetTime() < toastUntil) snprintf(doing, sizeof(doing), "%s", toast);
    else if (activityText) activityText(doing, sizeof(doing));
    if (doing[0]) {
        ui_icon(ICON_DOWNLOAD, 106, 9, 11, COL_ACCENT);
        ui_text_fit(116, 2, 132, 0.4f, COL_ACCENT, doing);
    }

    if (!batteryRead || osGetTime() - batteryRead > 5000) {
        PTMU_GetBatteryLevel(&battery);
        percentKnown = mcu && R_SUCCEEDED(MCUHWC_GetBatteryLevel(&percent));
        if (percent > 100) percent = 100;
        batteryRead = osGetTime();
    }
    float right = 364;
    if (percentKnown) {
        char level[8];
        snprintf(level, sizeof(level), "%u%%", (unsigned)percent);
        ui_text_right(right, 2, 0.42f, COL_TEXT, level);
        right -= ui_text_width(level, 0.42f) + 8;
    }

    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    char clock[32];
    if (t) {
        snprintf(clock, sizeof(clock), "%02d/%02d  %02d:%02d", t->tm_mday, t->tm_mon + 1, t->tm_hour,
                 t->tm_min);
        ui_text_right(right, 2, 0.42f, COL_TEXT, clock);
    }

    ui_round(368, 3, 26, 12, 2, COL_TEXT);
    ui_rect(394, 6, 3, 6, COL_TEXT);
    ui_rect(370, 5, 22, 8, BG_LIGHT);
    /* the icon agrees with the number when there is one */
    int cells = percentKnown ? (percent + 24) / 25 : battery > 4 ? 4 : battery;
    if (cells < 1) cells = 1;
    bool low = percentKnown ? percent <= 20 : battery <= 1;
    for (int i = 0; i < cells; i++)
        ui_rect(371 + i * 5.3f, 6, 4, 6, low ? COL_RED : COL_GREEN);
}

void ui_top_plain(void) { background(400); }

void ui_top(void)
{
    background(400);
    status_bar();
}

void ui_bottom(void) { background(320); }

void ui_dots(float y)
{
    for (int x = 20; x <= 380; x += 9) ui_rect(x, y, 3, 3, DOT_COLOR);
}

void ui_title(Icon icon, const char *title)
{
    char out[96];
    fit(title, 320, 0.68f, out, sizeof(out));
    float w = ui_text_width(out, 0.68f) + (icon == ICON_NONE ? 0 : 28);
    float x = 200 - w / 2;
    if (icon != ICON_NONE) {
        ui_icon(icon, x + 10, 31, 20, ui_icon_color(icon));
        x += 28;
    }
    ui_text(x, 21, 0.68f, COL_ACCENT, out);
    ui_dots(46);
}

void ui_hint(const char *hint)
{
    text_fit_center(200, 224, 390, 0.4f, COL_DIM, hint);
}

void ui_panel(float x, float y, float w, float h)
{
    ui_round(x, y, w, h, 7, COL_PANEL);
}

void ui_badge(float x, float y, float w, const char *label)
{
    ui_round(x, y, w, 15, 3, COL_BLUE);
    text_fit_center(x + w / 2, y + 1, w - 6, 0.4f, COL_WHITE, label);
}

/* The body of a glossy button; the selected one gets a breathing green ring. */
static void plate(float x, float y, float w, float h, bool selected)
{
    float r = h > 40 ? 9 : 7;
    ui_round(x + 1, y + 3, w - 2, h, r, BTN_SHADOW);
    if (selected) {
        float grow = (osGetTime() / 450) % 2 ? 3.0f : 2.5f;
        ui_round(x - grow, y - grow, w + 2 * grow, h + 2 * grow, r + grow, COL_SELECT);
    } else {
        ui_round(x, y, w, h, r, BTN_EDGE);
    }
    ui_round(x + 1.5f, y + 1.5f, w - 3, h - 3, r - 1.5f, BTN_LIGHT);
    float corner = r - 2;
    gradient(x + 2, y + h * 0.45f, w - 4, h * 0.55f - 2 - corner, BTN_LIGHT, BTN_DARK);
    ui_round(x + 2, y + h - 2 - 2 * corner, w - 4, 2 * corner, corner, BTN_DARK);
}

void ui_button(float x, float y, float w, float h, const char *label, Icon icon, bool selected)
{
    plate(x, y, w, h, selected);
    if (icon != ICON_NONE && h >= 50) {
        ui_icon(icon, x + w / 2, y + h / 2 - 11, h > 70 ? 34 : 24, ui_icon_color(icon));
        text_fit_center(x + w / 2, y + h - 23, w - 10, 0.48f, COL_TEXT, label);
    } else if (icon != ICON_NONE) {
        ui_icon(icon, x + 18, y + h / 2, 17, ui_icon_color(icon));
        text_fit_center(x + w / 2 + 12, y + h / 2 - 8, w - 40, 0.5f, COL_TEXT, label);
    } else {
        text_fit_center(x + w / 2, y + h / 2 - 8, w - 12, 0.52f, COL_TEXT, label);
    }
}

void ui_tabs(const char *left, const char *right)
{
    if (left) {
        ui_round(-8, TAB_Y, 118, 38, 9, TAB_COLOR);
        text_fit_center(52, TAB_Y + 6, 100, 0.52f, COL_WHITE, left);
    }
    if (right) {
        ui_round(210, TAB_Y, 118, 38, 9, TAB_COLOR);
        text_fit_center(268, TAB_Y + 6, 100, 0.52f, COL_WHITE, right);
    }
}

bool ui_touched(u32 down, float x, float y, float w, float h)
{
    if (!(down & KEY_TOUCH)) return false;
    touchPosition touch;
    hidTouchRead(&touch);
    return touch.px >= x && touch.px < x + w && touch.py >= y && touch.py < y + h;
}

int ui_tab_touched(u32 down)
{
    if (ui_touched(down, 0, TAB_Y, 112, 28)) return 1;
    if (ui_touched(down, 208, TAB_Y, 112, 28)) return 2;
    return 0;
}

void ui_format_size(uint64_t bytes, char *out, size_t size)
{
    if (bytes >= 1024ULL * 1024 * 1024)
        snprintf(out, size, "%.2f GB", bytes / (1024.0 * 1024 * 1024));
    else if (bytes >= 1024 * 1024)
        snprintf(out, size, "%.1f MB", bytes / (1024.0 * 1024));
    else if (bytes >= 1024)
        snprintf(out, size, "%.1f KB", bytes / 1024.0);
    else
        snprintf(out, size, "%u B", (unsigned)bytes);
}

/* ---- lists ---- */

static void list_clamp(UiList *l)
{
    if (l->sel >= l->count) l->sel = l->count - 1;
    if (l->sel < 0) l->sel = 0;
    if (l->sel < l->scroll) l->scroll = l->sel;
    if (l->sel >= l->scroll + ROWS) l->scroll = l->sel - ROWS + 1;
    if (l->scroll > l->count - ROWS) l->scroll = l->count - ROWS;
    if (l->scroll < 0) l->scroll = 0;
}

static void list_draw(UiList *l)
{
    ui_begin();
    ui_top();
    if (l->top) l->top(l->ctx, l->count ? l->sel : -1);
    else ui_title(ICON_NONE, l->title);
    ui_hint(l->hint);

    ui_bottom();
    text_fit_center(160, 4, 250, 0.5f, COL_TEXT, l->title);
    if (l->count) {
        char pos[32];
        snprintf(pos, sizeof(pos), "%d/%d", l->sel + 1, l->count);
        ui_text_right(316, 6, 0.36f, COL_DIM, pos);
    } else {
        ui_panel(30, 70, 260, 70);
        ui_text_center(160, 96, 0.55f, COL_DIM, tr(STR_EMPTY));
    }
    bool scrolls = l->count > ROWS;
    float width = scrolls ? 296 : 306;
    for (int i = 0; i < ROWS && l->scroll + i < l->count; i++) {
        int index = l->scroll + i;
        float y = LIST_Y + i * ROW_H;
        char label[300] = "", right[48] = "";
        bool marked = false;
        l->row(l->ctx, index, label, sizeof(label), right, sizeof(right), &marked);
        plate(7, y, width, ROW_H - 4, index == l->sel);
        if (marked) ui_round(9, y + 3, 6, ROW_H - 10, 3, COL_ORANGE);
        float x = 18;
        Icon icon = l->icon ? l->icon(l->ctx, index) : ICON_NONE;
        C2D_Image picture;
        if (l->image && l->image(l->ctx, index, &picture)) {
            ui_image(picture, x - 2, y + 2, 22, 22);
            x += 25;
        } else if (icon != ICON_NONE) {
            ui_icon(icon, x + 9, y + 13, 17, ui_icon_color(icon));
            x += 25;
        }
        float used = right[0] ? ui_text_width(right, 0.4f) : 0;
        if (used > 90) used = 90;
        ui_text_fit(x, y + 5, 7 + width - x - used - 18, 0.5f, COL_TEXT, label);
        if (right[0]) ui_text_right(7 + width - 9, y + 7, 0.4f, COL_DIM, right);
    }
    if (scrolls) {
        float track = ROWS * ROW_H - 4;
        float bar = track * ROWS / l->count;
        if (bar < 16) bar = 16;
        float at = LIST_Y + (track - bar) * l->scroll / (l->count - ROWS);
        ui_round(309, LIST_Y, 7, track, 3, COL_PANEL);
        ui_round(309, at, 7, bar, 3, BTN_EDGE);
    }
    ui_tabs(tr(STR_BACK), l->action);
    ui_end();
}

/* the sound of leaving a screen or going into something */
static u32 pressed(u32 key)
{
    audio_sfx(key == KEY_B ? SFX_BACK : SFX_SELECT);
    return key;
}

u32 ui_list_run(UiList *l)
{
    list_clamp(l);
    while (!g_quit) {
        if (l->idle && l->idle(l->ctx)) return UI_IDLE;
        list_draw(l);
        hidScanInput();
        u32 down = hidKeysDown();
        u32 repeat = hidKeysDownRepeat();
        int before = l->sel;
        if (l->count) {
            if (repeat & KEY_DOWN) l->sel = (l->sel + 1) % l->count;
            if (repeat & KEY_UP) l->sel = (l->sel + l->count - 1) % l->count;
            if (repeat & KEY_RIGHT) l->sel += ROWS;
            if (repeat & KEY_LEFT) l->sel -= ROWS;
            list_clamp(l);
        }
        if (l->sel != before) audio_sfx(SFX_MOVE);
        int tab = ui_tab_touched(down);
        if (tab == 1) return pressed(KEY_B);
        if (tab == 2 && l->action) return pressed(KEY_Y);
        if (ui_touched(down, 0, LIST_Y, 320, ROWS * ROW_H)) {
            touchPosition touch;
            hidTouchRead(&touch);
            int index = l->scroll + (touch.py - LIST_Y) / ROW_H;
            if (index < l->count) {
                if (index == l->sel) return pressed(KEY_A);
                l->sel = index;
                audio_sfx(SFX_MOVE);
            }
        }
        if ((down & KEY_A) && l->count) return pressed(KEY_A);
        if (down & KEY_B) return pressed(KEY_B);
        if (down & KEY_X) return pressed(KEY_X);
        if (down & KEY_Y) return pressed(KEY_Y);
        if (down & KEY_SELECT) return pressed(KEY_SELECT);
        if (down & KEY_START) return pressed(KEY_START);
    }
    return 0;
}

typedef struct { const char *const *items; const char *title; } MenuCtx;

static void menu_row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    (void)right; (void)rn; (void)marked;
    snprintf(label, ln, "%s", ((MenuCtx *)ctx)->items[i]);
}

static void menu_top(void *ctx, int sel)
{
    MenuCtx *m = ctx;
    ui_title(ICON_NONE, m->title);
    if (sel >= 0) {
        ui_panel(30, 90, 340, 50);
        text_fit_center(200, 105, 320, 0.62f, COL_TEXT, m->items[sel]);
    }
}

int ui_menu(const char *title, const char *const *items, int count)
{
    return ui_menu_at(title, items, count, 0);
}

int ui_menu_at(const char *title, const char *const *items, int count, int sel)
{
    MenuCtx ctx = { items, title };
    UiList list = { .title = title, .hint = tr(STR_HINT_MENU), .count = count,
                    .sel = sel, .ctx = &ctx, .row = menu_row, .top = menu_top };
    for (;;) {
        u32 key = ui_list_run(&list);
        if (key == KEY_A) return list.sel;
        if (key == KEY_B || key == 0) return -1;
    }
}

/* ---- the grid of big buttons ---- */

static void cell(int count, int i, float *x, float *y, float *w, float *h)
{
    int columns = count <= 4 ? 2 : 3;
    int rows = (count + columns - 1) / columns;
    *w = columns == 2 ? 144 : 96;
    *h = rows == 1 ? 120 : 88;
    int inRow = count - (i / columns) * columns;
    if (inRow > columns) inRow = columns;
    float gap = 8;
    float left = 160 - (inRow * *w + (inRow - 1) * gap) / 2;
    float top = 106 - (rows * *h + (rows - 1) * gap) / 2;
    *x = left + (i % columns) * (*w + gap);
    *y = top + (i / columns) * (*h + gap);
}

int ui_grid(UiGrid *g)
{
    int columns = g->count <= 4 ? 2 : 3;
    if (g->sel < 0 || g->sel >= g->count) g->sel = 0;
    while (!g_quit) {
        if (g->idle && g->idle(g->ctx)) return UI_GRID_IDLE;
        ui_begin();
        ui_top();
        if (g->top) g->top(g->ctx, g->sel);
        ui_bottom();
        for (int i = 0; i < g->count; i++) {
            float x, y, w, h;
            cell(g->count, i, &x, &y, &w, &h);
            ui_button(x, y, w, h, g->choices[i].label, g->choices[i].icon, i == g->sel);
        }
        if (g->exitLabel) {
            ui_round(20, TAB_Y, 280, 38, 9, TAB_COLOR);
            ui_round(100, TAB_Y + 7, 46, 14, 3, COL_WHITE);
            text_fit_center(123, TAB_Y + 7, 42, 0.38f, TAB_COLOR, "START");
            ui_text(154, TAB_Y + 6, 0.52f, COL_WHITE, g->exitLabel);
        } else {
            ui_tabs(tr(STR_BACK), NULL);
        }
        ui_end();

        hidScanInput();
        u32 down = hidKeysDown(), repeat = hidKeysDownRepeat();
        int before = g->sel;
        if (repeat & KEY_RIGHT) g->sel = (g->sel + 1) % g->count;
        if (repeat & KEY_LEFT) g->sel = (g->sel + g->count - 1) % g->count;
        if ((repeat & KEY_DOWN) && g->sel + columns < g->count) g->sel += columns;
        else if ((repeat & KEY_DOWN) && g->sel / columns < (g->count - 1) / columns) g->sel = g->count - 1;
        if ((repeat & KEY_UP) && g->sel >= columns) g->sel -= columns;
        if (g->sel != before) audio_sfx(SFX_MOVE);
        for (int i = 0; i < g->count; i++) {
            float x, y, w, h;
            cell(g->count, i, &x, &y, &w, &h);
            if (ui_touched(down, x, y, w, h)) {
                g->sel = i;
                audio_sfx(SFX_SELECT);
                return i;
            }
        }
        if (down & KEY_A) {
            audio_sfx(SFX_SELECT);
            return g->sel;
        }
        if (g->exitLabel) {
            if ((down & KEY_START) || ui_touched(down, 20, TAB_Y, 280, 28)) {
                audio_sfx(SFX_BACK);
                return -1;
            }
        } else if ((down & KEY_B) || ui_tab_touched(down) == 1) {
            audio_sfx(SFX_BACK);
            return -1;
        }
    }
    return -1;
}

/* ---- dialogs ---- */

typedef struct { const char *label; u32 key; float y; } Option;

static int options_of(const char *a, const char *y, const char *b, Option *out)
{
    int n = 0;
    if (a) out[n++] = (Option){ a, KEY_A, 0 };
    if (y) out[n++] = (Option){ y, KEY_Y, 0 };
    if (b) out[n++] = (Option){ b, KEY_B, 0 };
    float top = 112 - (n * 46 - 8) / 2.0f;
    for (int i = 0; i < n; i++) out[i].y = top + i * 46;
    return n;
}

static void dialog_frame(const char *title, const char *text, const Option *options, int count)
{
    ui_begin();
    ui_top();
    ui_title(ICON_NONE, title);
    ui_panel(16, 58, 368, 158);
    ui_text_wrap(28, 68, 344, 0.52f, COL_TEXT, text);
    ui_bottom();
    for (int i = 0; i < count; i++)
        ui_button(40, options[i].y, 240, 36, options[i].label, ICON_NONE, i == 0);
    ui_end();
}

u32 ui_dialog(const char *title, const char *text, const char *a, const char *y, const char *b)
{
    Option options[3];
    int count = options_of(a, y, b, options);
    while (!g_quit) {
        dialog_frame(title, text, options, count);
        hidScanInput();
        u32 down = hidKeysDown();
        for (int i = 0; i < count; i++)
            if ((down & options[i].key) || ui_touched(down, 40, options[i].y, 240, 36))
                return pressed(options[i].key);
        /* without a "no" button, B answers like the first one */
        if (!b && (down & KEY_B)) {
            audio_sfx(SFX_BACK);
            return KEY_A;
        }
    }
    return 0;
}

void ui_status(const char *title, const char *text)
{
    dialog_frame(title, text, NULL, 0);
}

void ui_message(const char *title, const char *text)
{
    ui_dialog(title, text, tr(STR_OK), NULL, NULL);
}

void ui_error(const char *text)
{
    audio_sfx(SFX_ERROR);
    ui_message(tr(STR_ERROR), text);
}

bool ui_confirm(const char *title, const char *text)
{
    return ui_dialog(title, text, tr(STR_YES), NULL, tr(STR_NO)) == KEY_A;
}

/* ---- progress ---- */

void ui_progress_begin(void)
{
    cancelRequested = false;
    cancelArmed = false;
    lastDraw = 0;
    progressStart = osGetTime();
    progressLast = 0;
}

bool ui_progress(const char *title, const char *detail, uint64_t done, uint64_t total)
{
    u64 now = osGetTime();
    if (now - lastDraw < 66) return cancelRequested || g_quit;
    lastDraw = now;
    /* a new file within the same job starts its speed over */
    if (done < progressLast) progressStart = now;
    progressLast = done;

    char amount[64] = "", percent[16] = "", speed[80] = "", a[24], b[24];
    ui_format_size(done, a, sizeof(a));
    if (total) {
        ui_format_size(total, b, sizeof(b));
        snprintf(amount, sizeof(amount), "%s / %s", a, b);
        snprintf(percent, sizeof(percent), "%u%%", (unsigned)(done >= total ? 100 : done * 100 / total));
    } else if (done) {
        snprintf(amount, sizeof(amount), "%s", a);
    }
    u64 elapsed = now - progressStart;
    if (elapsed > 1000 && done) {
        uint64_t rate = done * 1000 / elapsed;
        ui_format_size(rate, b, sizeof(b));
        if (total > done && rate)
            snprintf(speed, sizeof(speed), "%s/s  -  %us", b, (unsigned)((total - done) / rate));
        else
            snprintf(speed, sizeof(speed), "%s/s", b);
    }

    ui_begin();
    ui_top();
    ui_title(ICON_DOWNLOAD, title);
    ui_panel(16, 60, 368, 148);
    ui_text_fit(30, 72, 340, 0.55f, COL_TEXT, detail);
    ui_round(30, 106, 340, 18, 8, BTN_SHADOW);
    float part = total ? (done >= total ? 1.0f : (float)done / (float)total) : 0;
    if (total && part > 0) {
        float w = 16 + 324 * part;
        ui_round(30, 106, w, 18, 8, COL_ORANGE);
        ui_round(33, 108, w - 6, 7, 3, RGB(0xff, 0xc0, 0x45));
    } else if (!total) {
        ui_round(30 + (now / 6) % 280, 106, 60, 18, 8, COL_ORANGE);
    }
    ui_text(30, 134, 0.55f, COL_TEXT, amount);
    ui_text_right(370, 134, 0.55f, COL_TEXT, percent);
    ui_text(30, 160, 0.48f, COL_DIM, speed);
    ui_hint(tr(STR_HINT_CANCEL));
    ui_bottom();
    ui_panel(24, 40, 272, 70);
    ui_text_wrap(36, 50, 248, 0.46f, COL_DIM, tr(STR_DONT_CLOSE));
    ui_button(60, 140, 200, 40, tr(STR_CANCEL), ICON_NONE, false);
    ui_end();

    hidScanInput();
    u32 down = hidKeysDown() | hidKeysHeld();
    /* B still held from leaving the last screen does not count */
    if (!(down & KEY_B)) cancelArmed = true;
    if ((cancelArmed && (down & KEY_B)) || ui_touched(hidKeysDown(), 60, 140, 200, 40))
        cancelRequested = true;
    return cancelRequested || g_quit;
}

void ui_bar(float x, float y, float w, uint64_t done, uint64_t total)
{
    ui_round(x, y, w, 18, 8, BTN_SHADOW);
    if (!total || !done) return;
    float part = done >= total ? 1.0f : (float)done / (float)total;
    float filled = 16 + (w - 16) * part;
    ui_round(x, y, filled, 18, 8, COL_ORANGE);
    ui_round(x + 3, y + 2, filled - 6, 7, 3, RGB(0xff, 0xc0, 0x45));
}

void ui_image(C2D_Image image, float x, float y, float w, float h)
{
    float iw = image.subtex->width, ih = image.subtex->height;
    if (!iw || !ih) return;
    float scale = w / iw < h / ih ? w / iw : h / ih;
    C2D_DrawImageAt(image, x + (w - iw * scale) / 2, y + (h - ih * scale) / 2, 0.5f, NULL, scale, scale);
}

/* ---- long texts ---- */

#define TEXT_LINES 200
#define TEXT_SHOWN 9

/* Cuts text into lines that fit, at spaces when possible. */
static int split(const char *text, float maxw, float scale, char lines[][96])
{
    int count = 0;
    while (*text && count < TEXT_LINES) {
        size_t n = 0, space = 0;
        char line[96];
        while (text[n] && text[n] != '\n' && n < sizeof(line) - 5) {
            size_t next = n + 1;
            while (((unsigned char)text[next] & 0xC0) == 0x80 && next < sizeof(line) - 1) next++;
            memcpy(line, text, next);
            line[next] = 0;
            if (ui_text_width(line, scale) > maxw) break;
            if (text[n] == ' ') space = n;
            n = next;
        }
        if (text[n] && text[n] != '\n' && text[n] != ' ' && space) n = space;
        memcpy(lines[count], text, n);
        lines[count++][n] = 0;
        text += n;
        if (*text == '\n' || *text == ' ') text++;
    }
    return count;
}

void ui_scroll_text(const char *title, const char *text)
{
    static char lines[TEXT_LINES][96];
    int count = split(text, 344, 0.45f, lines);
    int last = count > TEXT_SHOWN ? count - TEXT_SHOWN : 0, first = 0;
    while (!g_quit) {
        ui_begin();
        ui_top();
        ui_title(ICON_NONE, title);
        ui_panel(16, 54, 368, 164);
        for (int i = 0; i < TEXT_SHOWN && first + i < count; i++)
            ui_text(28, 60 + i * 17, 0.45f, COL_TEXT, lines[first + i]);
        ui_hint(tr(STR_HINT_SCROLL));
        ui_bottom();
        if (last) {
            ui_button(60, 40, 200, 40, tr(STR_UP), ICON_NONE, false);
            ui_button(60, 100, 200, 40, tr(STR_DOWN), ICON_NONE, false);
        }
        ui_tabs(tr(STR_BACK), NULL);
        ui_end();

        hidScanInput();
        u32 down = hidKeysDown(), repeat = hidKeysDownRepeat();
        if ((repeat & KEY_DOWN) || ui_touched(down, 60, 100, 200, 40)) first++;
        if ((repeat & KEY_UP) || ui_touched(down, 60, 40, 200, 40)) first--;
        if (repeat & KEY_RIGHT) first += TEXT_SHOWN;
        if (repeat & KEY_LEFT) first -= TEXT_SHOWN;
        if (first > last) first = last;
        if (first < 0) first = 0;
        if ((down & (KEY_B | KEY_A)) || ui_tab_touched(down) == 1) return;
    }
}
