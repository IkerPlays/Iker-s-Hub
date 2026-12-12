/* The interface, in the style of the console's own menus. */
#pragma once
#include "app.h"
#include <citro2d.h>

#define RGB(r, g, b) C2D_Color32(r, g, b, 0xff)
#define COL_TEXT   RGB(0x52, 0x4b, 0x41)
#define COL_DIM    RGB(0x87, 0x7e, 0x60)
#define COL_PANEL  RGB(0xe2, 0xd8, 0x9e)
#define COL_ACCENT RGB(0x66, 0x46, 0xd9)
#define COL_BLUE   RGB(0x2b, 0x8c, 0xbd)
#define COL_GREEN  RGB(0x1f, 0x9a, 0x66)
#define COL_PINK   RGB(0xbd, 0x4f, 0x9c)
#define COL_RED    RGB(0xd2, 0x55, 0x3a)
#define COL_ORANGE RGB(0xe0, 0x84, 0x14)
#define COL_GOLD   RGB(0xb9, 0x92, 0x14)
#define COL_SELECT RGB(0x35, 0xd6, 0x74)
#define COL_WHITE  RGB(0xff, 0xff, 0xff)
#define COL_WARN   COL_ORANGE
#define COL_OK     COL_GREEN

typedef enum {
    ICON_NONE = -1,
    ICON_GAME, ICON_APPS, ICON_FOLDER, ICON_GEAR, ICON_QR, ICON_GLOBE, ICON_RECEIVE,
    ICON_TITLES, ICON_SD, ICON_CUBE, ICON_FILE, ICON_ZIP, ICON_STAR, ICON_DOWNLOAD,
    ICON_LANG, ICON_BELL, ICON_TRASH, ICON_FLASK, ICON_UPDATE, ICON_INFO, ICON_PLAY
} Icon;

void ui_icon(Icon icon, float cx, float cy, float size, u32 color);
u32 ui_icon_color(Icon icon);

void ui_init(void);
void ui_exit(void);

/* One frame: ui_begin, ui_top, draw, ui_bottom, draw, ui_end. */
void ui_begin(void);
void ui_top(void);       /* background and status bar */
void ui_top_plain(void); /* background only */
void ui_bottom(void);
void ui_end(void);

void ui_rect(float x, float y, float w, float h, u32 color);
void ui_round(float x, float y, float w, float h, float r, u32 color);
void ui_panel(float x, float y, float w, float h);
void ui_button(float x, float y, float w, float h, const char *label, Icon icon, bool selected);
/* A small blue label, as in the system's detail pages. */
void ui_badge(float x, float y, float w, const char *label);
void ui_text(float x, float y, float scale, u32 color, const char *text);
void ui_text_center(float cx, float y, float scale, u32 color, const char *text);
void ui_text_right(float x, float y, float scale, u32 color, const char *text);
float ui_text_width(const char *text, float scale);
/* Cut with "..." so it is never wider than maxw. */
void ui_text_fit(float x, float y, float maxw, float scale, u32 color, const char *text);
void ui_text_wrap(float x, float y, float maxw, float scale, u32 color, const char *text);
/* Title of the top screen, with its icon and a dotted line. */
void ui_title(Icon icon, const char *title);
void ui_dots(float y);
/* A line of controls at the bottom of the top screen. */
void ui_hint(const char *hint);
/* Grey tabs at the bottom corners of the lower screen; NULL to leave out. */
void ui_tabs(const char *left, const char *right);
/* 1 = left tab touched this frame, 2 = right tab, 0 = neither. */
int ui_tab_touched(u32 down);
/* true if the frame's touch landed inside the rectangle */
bool ui_touched(u32 down, float x, float y, float w, float h);

typedef struct UiList {
    const char *title;
    const char *hint;
    int count;
    int sel;
    int scroll;
    void *ctx;
    void (*row)(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked);
    Icon (*icon)(void *ctx, int i);
    void (*top)(void *ctx, int sel);
    const char *action; /* right tab label, pressed as Y */
    bool (*idle)(void *ctx); /* true = return UI_IDLE */
    /* a picture for the row in place of the icon; false while there is none */
    bool (*image)(void *ctx, int i, C2D_Image *out);
} UiList;

#define UI_IDLE 0xffffffffu

/* Runs until a button other than movement is pressed and returns it
   (KEY_A, KEY_B, KEY_X, KEY_Y, KEY_SELECT or KEY_START). 0 = quit. */
u32 ui_list_run(UiList *list);

typedef struct {
    const char *label;
    Icon icon;
} UiChoice;

typedef struct {
    UiChoice choices[6];
    int count;
    int sel;
    const char *exitLabel; /* bottom bar; NULL = "back" tab */
    void *ctx;
    void (*top)(void *ctx, int sel);
    bool (*idle)(void *ctx); /* true = return UI_GRID_IDLE */
} UiGrid;

#define UI_GRID_IDLE (-2)

/* Big buttons on the lower screen. Returns the chosen index, or -1. */
int ui_grid(UiGrid *grid);

/* Returns the chosen index, or -1. */
int ui_menu(const char *title, const char *const *items, int count);
/* the same, starting on a row */
int ui_menu_at(const char *title, const char *const *items, int count, int sel);
/* a, y, b label the buttons; NULL leaves one out. Returns the key, 0 = quit. */
u32 ui_dialog(const char *title, const char *text, const char *a, const char *y, const char *b);
void ui_message(const char *title, const char *text);
void ui_error(const char *text);
bool ui_confirm(const char *title, const char *text);
/* The app's own on-screen keyboard. false if cancelled. */
bool ui_keyboard(const char *hint, const char *initial, char *out, size_t size);
/* Shows one frame with a message, without waiting. */
void ui_status(const char *title, const char *text);

/* Call often during long work. Returns true if the user wants to cancel.
   total = 0 when unknown. */
void ui_progress_begin(void);
bool ui_progress(const char *title, const char *detail, uint64_t done, uint64_t total);

/* What is going on in the background, shown in the status bar. */
void ui_set_activity(void (*activity)(char *out, size_t size));
/* A short message in the status bar for a few seconds. */
void ui_toast(const char *text);
/* A progress bar; nothing filled while total is 0. */
void ui_bar(float x, float y, float w, uint64_t done, uint64_t total);
/* The picture fitted inside the box, centred. */
void ui_image(C2D_Image image, float x, float y, float w, float h);
/* Grows by one with each frame drawn. */
uint32_t ui_frame(void);
/* A long text on the top screen, scrolled with up and down, until B. */
void ui_scroll_text(const char *title, const char *text);

void ui_format_size(uint64_t bytes, char *out, size_t size);
