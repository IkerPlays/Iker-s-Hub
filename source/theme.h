/* The colours of the whole interface. */
#pragma once
#include <citro2d.h>

typedef struct {
    u32 text, dim, panel, accent;
    u32 bgLight, bgDark, btnLight, btnDark, btnEdge, btnShadow, tab, dot, paper;
    u32 blue, green, pink, red, orange, gold;
} Theme;

#define THEME_COUNT 5

extern const Theme *g_theme;

void theme_set(int index);
