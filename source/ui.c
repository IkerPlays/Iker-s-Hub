#include "ui.h"
#include "i18n.h"

#define ROWS 8
#define ROW_H 24
#define LIST_Y 28

static C3D_RenderTarget *topTarget, *bottomTarget;
static C2D_TextBuf textBuf, measureBuf;
static bool cancelRequested;
static u64 lastDraw;

void ui_init(void)
{
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS * 2);
    C2D_Prepare();
    topTarget = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    bottomTarget = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    textBuf = C2D_TextBufNew(8192);
    measureBuf = C2D_TextBufNew(2048);
}

void ui_exit(void)
{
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
}

static void target(C3D_RenderTarget *t)
{
    C2D_TargetClear(t, COL_BG);
    C2D_SceneBegin(t);
}

void ui_top(void) { target(topTarget); }
void ui_bottom(void) { target(bottomTarget); }
void ui_end(void) { C3D_FrameEnd(0); }

void ui_rect(float x, float y, float w, float h, u32 color)
{
    C2D_DrawRectSolid(x, y, 0.5f, w, h, color);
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

static float width_of(const char *s, float scale)
{
    C2D_Text text;
    float w = 0, h = 0;
    C2D_TextBufClear(measureBuf);
    C2D_TextParse(&text, measureBuf, s);
    C2D_TextGetDimensions(&text, scale, scale, &w, &h);
    return w;
}

void ui_text_fit(float x, float y, float maxw, float scale, u32 color, const char *s)
{
    char buf[300];
    if (!s) return;
    snprintf(buf, sizeof(buf) - 4, "%s", s);
    size_t len = strlen(buf);
    /* never leave half of a UTF-8 character behind */
    while (len && ((unsigned char)buf[len - 1] & 0x80)) {
        size_t i = len - 1;
        while (i && ((unsigned char)buf[i] & 0xC0) == 0x80) i--;
        unsigned char lead = (unsigned char)buf[i];
        size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
        if (len - i >= need) break;
        len = i;
        buf[len] = 0;
    }
    if (width_of(buf, scale) <= maxw && strlen(s) == len) {
        ui_text(x, y, scale, color, buf);
        return;
    }
    char out[304];
    for (;;) {
        snprintf(out, sizeof(out), "%s...", buf);
        if (!len || width_of(out, scale) <= maxw) break;
        do {
            len--;
        } while (len && ((unsigned char)buf[len] & 0xC0) == 0x80);
        buf[len] = 0;
    }
    ui_text(x, y, scale, color, out);
}

void ui_text_wrap(float x, float y, float maxw, float scale, u32 color, const char *s)
{
    C2D_Text text;
    if (!s || !*s) return;
    C2D_TextParse(&text, textBuf, s);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor | C2D_WordWrap, x, y, 0.5f, scale, scale, color, (double)maxw);
}

void ui_header(const char *title)
{
    ui_rect(0, 0, 400, 26, COL_PANEL);
    ui_rect(0, 26, 400, 2, COL_ACCENT);
    ui_text_fit(8, 4, 300, 0.6f, COL_TEXT, title);
}

void ui_footer(const char *hint)
{
    ui_rect(0, 220, 320, 20, COL_PANEL);
    ui_text_fit(6, 223, 308, 0.45f, COL_DIM, hint);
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

static void list_clamp(UiList *l)
{
    if (l->sel >= l->count) l->sel = l->count - 1;
    if (l->sel < 0) l->sel = 0;
    if (l->sel < l->scroll) l->scroll = l->sel;
    if (l->sel >= l->scroll + ROWS) l->scroll = l->sel - ROWS + 1;
    if (l->scroll < 0) l->scroll = 0;
}

static void list_draw(UiList *l)
{
    ui_begin();
    ui_top();
    if (l->top) l->top(l->ctx, l->count ? l->sel : -1);
    else ui_header(l->title);

    ui_bottom();
    ui_rect(0, 0, 320, 24, COL_PANEL);
    ui_text_fit(8, 4, 250, 0.55f, COL_TEXT, l->title);
    if (l->count) {
        char pos[32];
        snprintf(pos, sizeof(pos), "%d/%d", l->sel + 1, l->count);
        ui_text(270, 6, 0.42f, COL_DIM, pos);
    } else {
        ui_text_center(160, 100, 0.55f, COL_DIM, tr(STR_EMPTY));
    }
    for (int i = 0; i < ROWS && l->scroll + i < l->count; i++) {
        int index = l->scroll + i;
        float y = LIST_Y + i * ROW_H;
        char label[300] = "", right[48] = "";
        bool marked = false;
        l->row(l->ctx, index, label, sizeof(label), right, sizeof(right), &marked);
        ui_rect(4, y, 312, ROW_H - 2, index == l->sel ? COL_ACCENT : COL_PANEL);
        if (marked) ui_rect(4, y, 5, ROW_H - 2, COL_WARN);
        ui_text_fit(14, y + 3, right[0] ? 222 : 296, 0.5f, COL_TEXT, label);
        if (right[0]) ui_text_fit(244, y + 4, 68, 0.42f, index == l->sel ? COL_TEXT : COL_DIM, right);
    }
    ui_footer(l->hint);
    ui_end();
}

u32 ui_list_run(UiList *l)
{
    list_clamp(l);
    while (!g_quit) {
        list_draw(l);
        hidScanInput();
        u32 down = hidKeysDown();
        u32 repeat = hidKeysDownRepeat();
        if (l->count) {
            if (repeat & KEY_DOWN) l->sel = (l->sel + 1) % l->count;
            if (repeat & KEY_UP) l->sel = (l->sel + l->count - 1) % l->count;
            if (repeat & KEY_RIGHT) l->sel += ROWS;
            if (repeat & KEY_LEFT) l->sel -= ROWS;
            list_clamp(l);
        }
        if (down & KEY_TOUCH) {
            touchPosition touch;
            hidTouchRead(&touch);
            if (touch.py >= LIST_Y && touch.py < LIST_Y + ROWS * ROW_H) {
                int index = l->scroll + (touch.py - LIST_Y) / ROW_H;
                if (index < l->count) {
                    if (index == l->sel) return KEY_A;
                    l->sel = index;
                }
            }
        }
        if ((down & KEY_A) && l->count) return KEY_A;
        if (down & KEY_B) return KEY_B;
        if (down & KEY_X) return KEY_X;
        if (down & KEY_Y) return KEY_Y;
        if (down & KEY_SELECT) return KEY_SELECT;
        if (down & KEY_START) return KEY_START;
    }
    return 0;
}

typedef struct { const char *const *items; } MenuCtx;

static void menu_row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    (void)right; (void)rn; (void)marked;
    snprintf(label, ln, "%s", ((MenuCtx *)ctx)->items[i]);
}

int ui_menu(const char *title, const char *const *items, int count)
{
    MenuCtx ctx = { items };
    UiList list = { .title = title, .hint = tr(STR_HINT_MENU), .count = count,
                    .ctx = &ctx, .row = menu_row };
    for (;;) {
        u32 key = ui_list_run(&list);
        if (key == KEY_A) return list.sel;
        if (key == KEY_B || key == 0) return -1;
    }
}

static void dialog_frame(const char *title, const char *text, const char *hint)
{
    ui_begin();
    ui_top();
    ui_header(title);
    ui_text_wrap(16, 44, 368, 0.55f, COL_TEXT, text);
    ui_bottom();
    ui_footer(hint);
    ui_end();
}

u32 ui_dialog(const char *title, const char *text, const char *hint, u32 mask)
{
    while (!g_quit) {
        dialog_frame(title, text, hint);
        hidScanInput();
        u32 down = hidKeysDown() & mask;
        if (down) return down;
    }
    return 0;
}

void ui_status(const char *title, const char *text)
{
    dialog_frame(title, text, "");
}

void ui_message(const char *title, const char *text)
{
    ui_dialog(title, text, tr(STR_HINT_OK), KEY_A | KEY_B);
}

void ui_error(const char *text)
{
    ui_message(tr(STR_ERROR), text);
}

bool ui_confirm(const char *title, const char *text)
{
    return (ui_dialog(title, text, tr(STR_HINT_CONFIRM), KEY_A | KEY_B) & KEY_A) != 0;
}

bool ui_keyboard(const char *hint, const char *initial, char *out, size_t size)
{
    SwkbdState swkbd;
    swkbdInit(&swkbd, SWKBD_TYPE_NORMAL, 2, (int)size / 3);
    swkbdSetHintText(&swkbd, hint);
    if (initial) swkbdSetInitialText(&swkbd, initial);
    swkbdSetValidation(&swkbd, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    SwkbdButton button = swkbdInputText(&swkbd, out, size);
    return button == SWKBD_BUTTON_RIGHT;
}

void ui_progress_begin(void)
{
    cancelRequested = false;
    lastDraw = 0;
}

bool ui_progress(const char *title, const char *detail, uint64_t done, uint64_t total)
{
    u64 now = osGetTime();
    if (now - lastDraw < 66) return cancelRequested || g_quit;
    lastDraw = now;

    char line[96], a[24], b[24];
    ui_format_size(done, a, sizeof(a));
    if (total) {
        ui_format_size(total, b, sizeof(b));
        snprintf(line, sizeof(line), "%s / %s  (%u%%)", a, b, (unsigned)(done * 100 / total));
    } else {
        snprintf(line, sizeof(line), "%s", a);
    }

    ui_begin();
    ui_top();
    ui_header(title);
    ui_text_fit(16, 60, 368, 0.55f, COL_TEXT, detail);
    ui_rect(16, 110, 368, 18, COL_PANEL);
    if (total) {
        float part = done >= total ? 1.0f : (float)done / (float)total;
        ui_rect(16, 110, 368 * part, 18, COL_ACCENT);
    }
    ui_text_center(200, 138, 0.5f, COL_DIM, line);
    ui_bottom();
    ui_footer(tr(STR_HINT_CANCEL));
    ui_end();

    hidScanInput();
    if ((hidKeysDown() | hidKeysHeld()) & KEY_B) cancelRequested = true;
    return cancelRequested || g_quit;
}
