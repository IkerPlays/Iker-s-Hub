/* The app's own keyboard: the system one crashed the CIA when opened. */
#include "ui.h"
#include "i18n.h"

#define COLS 10
#define ROWS 4
#define KEY_W 31
#define KEY_H 32
#define GRID_X 5
#define GRID_Y 8
#define SPECIAL_Y (GRID_Y + ROWS * (KEY_H + 4))
#define SPECIALS 5

static const char *const pages[3][ROWS][COLS] = {
    {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0" },
        { "q", "w", "e", "r", "t", "y", "u", "i", "o", "p" },
        { "a", "s", "d", "f", "g", "h", "j", "k", "l", "ñ" },
        { "z", "x", "c", "v", "b", "n", "m", ".", "-", "/" },
    },
    {
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0" },
        { "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P" },
        { "A", "S", "D", "F", "G", "H", "J", "K", "L", "Ñ" },
        { "Z", "X", "C", "V", "B", "N", "M", ":", "_", "?" },
    },
    {
        { "!", "@", "#", "$", "%", "&", "*", "(", ")", "=" },
        { "+", "-", "_", "/", "\\", ":", ";", "'", "\"", "~" },
        { "?", "¿", "¡", "[", "]", "{", "}", "<", ">", "|" },
        { "á", "é", "í", "ó", "ú", "ü", "^", "`", ",", "." },
    },
};

enum { SP_SHIFT, SP_SYMBOLS, SP_SPACE, SP_HTTPS, SP_DELETE };

static const int specialX[SPECIALS + 1] = { 5, 55, 105, 201, 265, 315 };

static void add(char *text, size_t size, const char *piece)
{
    size_t n = strlen(text), m = strlen(piece);
    if (n + m < size) memcpy(text + n, piece, m + 1);
}

static void erase(char *text)
{
    size_t n = strlen(text);
    while (n) {
        n--;
        if (((unsigned char)text[n] & 0xC0) != 0x80) break;
    }
    text[n] = 0;
}

static bool blank(const char *text)
{
    return !text[strspn(text, " ")];
}

bool ui_keyboard(const char *hint, const char *initial, char *out, size_t size)
{
    char text[URL_LEN];
    size_t limit = size < sizeof(text) ? size : sizeof(text);
    snprintf(text, limit, "%s", initial ? initial : "");
    int page = 0, row = 1, col = 0;

    while (!g_quit) {
        char label[2][8];
        snprintf(label[0], sizeof(label[0]), "%s", page == 1 ? "abc" : "ABC");
        snprintf(label[1], sizeof(label[1]), "%s", page == 2 ? "abc" : "#+=");
        const char *specials[SPECIALS] = { label[0], label[1], tr(STR_SPACE), "https://", "<-" };

        ui_begin();
        ui_top();
        ui_title(ICON_NONE, hint);
        ui_panel(16, 62, 368, 120);
        char shown[URL_LEN + 2];
        snprintf(shown, sizeof(shown), "%s_", text);
        /* long links have no spaces, so they are cut into lines here */
        const char *p = shown;
        for (int line = 0; line < 6 && *p; line++) {
            char piece[128];
            size_t n = 0;
            while (p[n] && n < sizeof(piece) - 5) {
                size_t step = 1;
                while (((unsigned char)p[n + step] & 0xC0) == 0x80) step++;
                memcpy(piece, p, n + step);
                piece[n + step] = 0;
                if (ui_text_width(piece, 0.55f) > 344) break;
                n += step;
            }
            memcpy(piece, p, n);
            piece[n] = 0;
            ui_text(28, 70 + line * 18, 0.55f, COL_TEXT, piece);
            p += n;
        }
        ui_hint(tr(STR_HINT_KEYBOARD));

        ui_bottom();
        for (int r = 0; r < ROWS; r++)
            for (int c = 0; c < COLS; c++)
                ui_button(GRID_X + c * KEY_W, GRID_Y + r * (KEY_H + 4), KEY_W - 3, KEY_H, pages[page][r][c],
                          ICON_NONE, row == r && col == c);
        for (int i = 0; i < SPECIALS; i++)
            ui_button(specialX[i], SPECIAL_Y, specialX[i + 1] - specialX[i] - 3, KEY_H, specials[i],
                      ICON_NONE, row == ROWS && col == i);
        ui_tabs(tr(STR_CANCEL), "OK");
        ui_end();

        hidScanInput();
        u32 down = hidKeysDown(), repeat = hidKeysDownRepeat();
        int width = row == ROWS ? SPECIALS : COLS;
        if (repeat & KEY_RIGHT) col = (col + 1) % width;
        if (repeat & KEY_LEFT) col = (col + width - 1) % width;
        if (repeat & (KEY_DOWN | KEY_UP)) {
            int next = (row + (repeat & KEY_DOWN ? 1 : ROWS)) % (ROWS + 1);
            if (row == ROWS && next != ROWS) col *= 2;
            if (next == ROWS && row != ROWS) col /= 2;
            row = next;
        }
        int press = -1; /* a special key, or -1 */
        const char *piece = NULL;
        if (down & KEY_A) {
            if (row == ROWS) press = col;
            else piece = pages[page][row][col];
        }
        for (int r = 0; r < ROWS; r++)
            for (int c = 0; c < COLS; c++)
                if (ui_touched(down, GRID_X + c * KEY_W, GRID_Y + r * (KEY_H + 4), KEY_W, KEY_H + 4)) {
                    row = r;
                    col = c;
                    piece = pages[page][r][c];
                }
        for (int i = 0; i < SPECIALS; i++)
            if (ui_touched(down, specialX[i], SPECIAL_Y, specialX[i + 1] - specialX[i], KEY_H)) {
                row = ROWS;
                col = i;
                press = i;
            }
        if (repeat & KEY_B) press = SP_DELETE;
        if (down & KEY_Y) press = SP_SHIFT;
        if (down & KEY_X) press = SP_SPACE;

        if (piece) add(text, limit, piece);
        switch (press) {
        case SP_SHIFT: page = page == 1 ? 0 : 1; break;
        case SP_SYMBOLS: page = page == 2 ? 0 : 2; break;
        case SP_SPACE: add(text, limit, " "); break;
        case SP_HTTPS:
            if (!strstr(text, "https://")) add(text, limit, "https://");
            break;
        case SP_DELETE: erase(text); break;
        }

        int tab = ui_tab_touched(down);
        if (tab == 1 || (down & KEY_SELECT)) return false;
        if ((tab == 2 || (down & KEY_START)) && !blank(text)) {
            snprintf(out, size, "%s", text);
            return true;
        }
    }
    return false;
}
