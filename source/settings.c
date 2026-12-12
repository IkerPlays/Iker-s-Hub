#include "app.h"
#include "config.h"
#include "core/util.h"
#include "i18n.h"
#include "ui.h"

enum { SET_LANG, SET_CHECK, SET_DELETE, SET_DEV, SET_SERVER, SET_UPDATE, SET_ABOUT, SET_COUNT };

static void row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    (void)ctx; (void)marked;
    static const StringId names[SET_COUNT] = {
        STR_LANGUAGE, STR_CHECK_ON_START, STR_DELETE_AFTER, STR_DEVBUILDS,
        STR_SERVER, STR_UPDATE_APP, STR_ABOUT
    };
    snprintf(label, ln, "%s", tr(names[i]));
    if (i == SET_CHECK) snprintf(right, rn, "%s", tr(g_config.checkOnStart ? STR_ON : STR_OFF));
    if (i == SET_DELETE) snprintf(right, rn, "%s", tr(g_config.deleteCia ? STR_ON : STR_OFF));
    if (i == SET_DEV) snprintf(right, rn, "%s", tr(g_config.devbuilds ? STR_ON : STR_OFF));
}

static void top(void *ctx, int sel)
{
    (void)ctx;
    ui_header(tr(STR_SETTINGS));
    ui_text_center(200, 80, 0.9f, COL_ACCENT, "Iker's Hub");
    ui_text_center(200, 112, 0.5f, COL_DIM, "v" APP_VERSION);
    if (sel == SET_SERVER) ui_text_wrap(16, 150, 368, 0.45f, COL_TEXT, g_config.server);
}

void screen_settings(void)
{
    int sel = 0;
    while (!g_quit) {
        UiList list = { .title = tr(STR_SETTINGS), .hint = tr(STR_HINT_MENU), .count = SET_COUNT,
                        .sel = sel, .row = row, .top = top };
        u32 key = ui_list_run(&list);
        if (key == KEY_B || key == 0) return;
        if (key != KEY_A) continue;
        sel = list.sel;
        switch (sel) {
        case SET_LANG:
            g_config.lang = !g_config.lang;
            i18n_set(g_config.lang);
            config_save();
            break;
        case SET_CHECK:
            g_config.checkOnStart = !g_config.checkOnStart;
            config_save();
            break;
        case SET_DELETE:
            g_config.deleteCia = !g_config.deleteCia;
            config_save();
            break;
        case SET_DEV:
            g_config.devbuilds = !g_config.devbuilds;
            config_save();
            break;
        case SET_SERVER: {
            char url[URL_LEN];
            if (!ui_keyboard(tr(STR_SERVER), g_config.server, url, sizeof(url))) break;
            if (strncmp(url, "https://", 8) || !url_is_http(url)) {
                ui_error(tr(STR_HTTPS_ONLY));
                break;
            }
            snprintf(g_config.server, sizeof(g_config.server), "%s", url);
            config_save();
            break;
        }
        case SET_UPDATE:
            self_update(false);
            break;
        case SET_ABOUT:
            ui_message("Iker's Hub v" APP_VERSION,
                       "Iker's Studio\nlibctru, citro2d, libcurl, Mbed TLS, zlib, cJSON (MIT), quirc (ISC)");
            break;
        }
    }
}
