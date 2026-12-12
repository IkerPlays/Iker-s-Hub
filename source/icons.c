/* Icons drawn with shapes, so they stay sharp at any size. */
#include "ui.h"

static float ox, oy, unit;
static u32 ink;

#define PAPER RGB(0xfa, 0xf7, 0xe8)

/* coordinates are on a 24x24 grid centred on (12, 12) */
static void box(float x, float y, float w, float h, u32 c)
{
    C2D_DrawRectSolid(ox + x * unit, oy + y * unit, 0.5f, w * unit, h * unit, c);
}

static void dot(float x, float y, float r, u32 c)
{
    C2D_DrawCircleSolid(ox + x * unit, oy + y * unit, 0.5f, r * unit, c);
}

static void tri(float x0, float y0, float x1, float y1, float x2, float y2, u32 c)
{
    C2D_DrawTriangle(ox + x0 * unit, oy + y0 * unit, c, ox + x1 * unit, oy + y1 * unit, c,
                     ox + x2 * unit, oy + y2 * unit, c, 0.5f);
}

static void line(float x0, float y0, float x1, float y1, float t, u32 c)
{
    C2D_DrawLine(ox + x0 * unit, oy + y0 * unit, c, ox + x1 * unit, oy + y1 * unit, c,
                 t * unit, 0.5f);
}

static void sheet(u32 c)
{
    box(5, 2, 10, 20, c);
    box(15, 7, 4, 15, c);
    tri(15, 2, 19, 7, 15, 7, c);
    box(7, 4, 7, 16, PAPER);
    box(14, 9, 3, 11, PAPER);
}

u32 ui_icon_color(Icon icon)
{
    switch (icon) {
    case ICON_GAME: case ICON_STAR: return COL_ACCENT;
    case ICON_APPS: case ICON_GLOBE: return COL_GREEN;
    case ICON_FOLDER: case ICON_UPDATE: case ICON_BELL: return COL_ORANGE;
    case ICON_QR: case ICON_CUBE: case ICON_DOWNLOAD: case ICON_SD: case ICON_INFO: return COL_BLUE;
    case ICON_RECEIVE: case ICON_ZIP: return COL_PINK;
    case ICON_TITLES: case ICON_FLASK: return COL_GOLD;
    case ICON_TRASH: return COL_RED;
    default: return COL_TEXT;
    }
}

void ui_icon(Icon icon, float cx, float cy, float size, u32 color)
{
    unit = size / 24.0f;
    ox = cx - size / 2;
    oy = cy - size / 2;
    ink = color;
    switch (icon) {
    case ICON_GAME:
        dot(7, 13, 6, ink);
        dot(17, 13, 6, ink);
        box(7, 7, 10, 10, ink);
        box(4.5f, 11.8f, 6, 2.4f, PAPER);
        box(6.3f, 10, 2.4f, 6, PAPER);
        dot(16, 11, 1.5f, PAPER);
        dot(18.5f, 14.5f, 1.5f, PAPER);
        break;
    case ICON_APPS:
        for (int i = 0; i < 4; i++) {
            float x = i % 2 ? 13 : 3, y = i / 2 ? 13 : 3;
            box(x, y + 1.5f, 8, 5, ink);
            box(x + 1.5f, y, 5, 8, ink);
            dot(x + 1.5f, y + 1.5f, 1.5f, ink);
            dot(x + 6.5f, y + 1.5f, 1.5f, ink);
            dot(x + 1.5f, y + 6.5f, 1.5f, ink);
            dot(x + 6.5f, y + 6.5f, 1.5f, ink);
        }
        break;
    case ICON_FOLDER:
        box(2, 5, 8, 4, ink);
        box(2, 7, 20, 13, ink);
        box(4, 10, 16, 8, PAPER);
        break;
    case ICON_GEAR:
        for (int i = 0; i < 4; i++) {
            static const float ends[4][4] = {
                { 12, 2, 12, 22 }, { 2, 12, 22, 12 }, { 5, 5, 19, 19 }, { 19, 5, 5, 19 } };
            line(ends[i][0], ends[i][1], ends[i][2], ends[i][3], 3.6f, ink);
        }
        dot(12, 12, 7, ink);
        dot(12, 12, 3, PAPER);
        break;
    case ICON_QR:
        for (int i = 0; i < 3; i++) {
            float x = i == 1 ? 14 : 2, y = i == 2 ? 14 : 2;
            box(x, y, 8, 8, ink);
            box(x + 2, y + 2, 4, 4, PAPER);
            box(x + 3, y + 3, 2, 2, ink);
        }
        box(14, 14, 3, 3, ink);
        box(19, 14, 3, 3, ink);
        box(16.5f, 17, 3, 3, ink);
        box(14, 19, 3, 3, ink);
        box(19, 19, 3, 3, ink);
        break;
    case ICON_GLOBE:
        dot(12, 12, 10, ink);
        dot(12, 12, 8, PAPER);
        line(3, 12, 21, 12, 1.6f, ink);
        line(12, 3, 12, 21, 1.6f, ink);
        line(5, 7, 19, 7, 1.4f, ink);
        line(5, 17, 19, 17, 1.4f, ink);
        break;
    case ICON_RECEIVE:
        box(3, 14, 18, 7, ink);
        box(5, 14, 14, 4, PAPER);
        box(10, 2, 4, 9, ink);
        tri(6, 10, 18, 10, 12, 17, ink);
        break;
    case ICON_DOWNLOAD:
        box(10, 3, 4, 9, ink);
        tri(5.5f, 10, 18.5f, 10, 12, 17, ink);
        box(4, 18.5f, 16, 3, ink);
        break;
    case ICON_TITLES:
        sheet(ink);
        box(9, 7, 6, 2, ink);
        box(9, 11, 6, 2, ink);
        box(9, 15, 4, 2, ink);
        break;
    case ICON_SD:
        box(5, 7, 14, 15, ink);
        box(9, 2, 10, 5, ink);
        tri(5, 7, 9, 2, 9, 7, ink);
        for (int i = 0; i < 3; i++) box(10 + i * 2.8f, 4, 1.4f, 4, PAPER);
        box(8, 13, 8, 6, PAPER);
        break;
    case ICON_CUBE:
        tri(12, 2, 21, 7, 12, 12, ink);
        tri(12, 2, 3, 7, 12, 12, ink);
        tri(3, 8.5f, 11, 13, 11, 22, ink);
        tri(3, 8.5f, 3, 17.5f, 11, 22, ink);
        tri(21, 8.5f, 13, 13, 13, 22, ink);
        tri(21, 8.5f, 21, 17.5f, 13, 22, ink);
        break;
    case ICON_FILE:
        sheet(ink);
        break;
    case ICON_ZIP:
        sheet(ink);
        for (int i = 0; i < 5; i++) box(i % 2 ? 12 : 10, 4 + i * 2.6f, 2, 2.6f, ink);
        box(9.5f, 17, 5, 4, ink);
        break;
    case ICON_STAR: {
        static const float p[10][2] = { { 12.0f, 1.8f }, { 14.8f, 8.9f }, { 22.5f, 9.4f }, { 16.6f, 14.3f }, { 18.5f, 21.7f }, { 12.0f, 17.6f }, { 5.5f, 21.7f }, { 7.4f, 14.3f }, { 1.5f, 9.4f }, { 9.2f, 8.9f } };
        for (int i = 0; i < 10; i++)
            tri(12, 12.8f, p[i][0], p[i][1], p[(i + 1) % 10][0], p[(i + 1) % 10][1], ink);
        break;
    }
    case ICON_LANG:
        dot(12, 11, 9, ink);
        tri(5, 14, 11, 19, 4, 22, ink);
        box(7, 8, 10, 2, PAPER);
        box(7, 12, 7, 2, PAPER);
        break;
    case ICON_BELL:
        dot(12, 10, 7, ink);
        box(5, 10, 14, 7, ink);
        box(3, 16, 18, 3, ink);
        dot(12, 20.5f, 2.2f, ink);
        break;
    case ICON_TRASH:
        box(4, 5, 16, 3, ink);
        box(9, 2, 6, 3, ink);
        box(6, 9, 12, 13, ink);
        box(9, 11, 2, 9, PAPER);
        box(13, 11, 2, 9, PAPER);
        break;
    case ICON_FLASK:
        box(9, 2, 6, 9, ink);
        tri(9, 9, 3, 21, 21, 21, ink);
        tri(9, 9, 15, 9, 21, 21, ink);
        box(11, 3, 2, 8, PAPER);
        break;
    case ICON_UPDATE:
        dot(12, 12, 10, ink);
        dot(12, 12, 6.5f, PAPER);
        box(12, 1, 11, 9, PAPER);
        tri(12, 1, 20, 6, 12, 10, ink);
        break;
    case ICON_INFO:
        dot(12, 12, 10, ink);
        box(10.5f, 10, 3, 8, PAPER);
        dot(12, 7, 1.8f, PAPER);
        break;
    case ICON_PLAY:
        tri(6, 3, 21, 12, 6, 21, ink);
        break;
    default:
        break;
    }
}
