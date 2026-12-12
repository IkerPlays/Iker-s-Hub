#pragma once
#include "app.h"
#include <citro2d.h>

#define COL_BG     C2D_Color32(0x12, 0x14, 0x1d, 0xff)
#define COL_PANEL  C2D_Color32(0x1e, 0x22, 0x31, 0xff)
#define COL_ACCENT C2D_Color32(0x7c, 0x5c, 0xff, 0xff)
#define COL_TEXT   C2D_Color32(0xf2, 0xf3, 0xf8, 0xff)
#define COL_DIM    C2D_Color32(0x98, 0x9e, 0xb3, 0xff)
#define COL_WARN   C2D_Color32(0xff, 0xc8, 0x4a, 0xff)
#define COL_OK     C2D_Color32(0x4c, 0xd9, 0x8a, 0xff)

void ui_init(void);
void ui_exit(void);

/* One frame: ui_begin, ui_top, draw, ui_bottom, draw, ui_end. */
void ui_begin(void);
void ui_top(void);
void ui_bottom(void);
void ui_end(void);

void ui_rect(float x, float y, float w, float h, u32 color);
void ui_text(float x, float y, float scale, u32 color, const char *text);
void ui_text_center(float cx, float y, float scale, u32 color, const char *text);
/* Cut with "..." so it is never wider than maxw. */
void ui_text_fit(float x, float y, float maxw, float scale, u32 color, const char *text);
void ui_text_wrap(float x, float y, float maxw, float scale, u32 color, const char *text);
void ui_header(const char *title);
void ui_footer(const char *hint);

typedef struct UiList {
    const char *title;
    const char *hint;
    int count;
    int sel;
    int scroll;
    void *ctx;
    void (*row)(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked);
    void (*top)(void *ctx, int sel);
} UiList;

/* Runs until a button other than movement is pressed and returns it
   (KEY_A, KEY_B, KEY_X, KEY_Y, KEY_SELECT or KEY_START). 0 = quit. */
u32 ui_list_run(UiList *list);

/* Returns the chosen index, or -1. */
int ui_menu(const char *title, const char *const *items, int count);
/* Waits for one of the keys in mask and returns it. 0 = quit. */
u32 ui_dialog(const char *title, const char *text, const char *hint, u32 mask);
void ui_message(const char *title, const char *text);
void ui_error(const char *text);
bool ui_confirm(const char *title, const char *text);
bool ui_keyboard(const char *hint, const char *initial, char *out, size_t size);
/* Shows one frame with a message, without waiting. */
void ui_status(const char *title, const char *text);

/* Call often during long work. Returns true if the user wants to cancel.
   total = 0 when unknown. */
void ui_progress_begin(void);
bool ui_progress(const char *title, const char *detail, uint64_t done, uint64_t total);

void ui_format_size(uint64_t bytes, char *out, size_t size);
