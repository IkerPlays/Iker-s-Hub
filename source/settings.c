#include "app.h"
#include "config.h"
#include "core/util.h"
#include "i18n.h"
#include "images.h"
#include "ui.h"

enum { SET_LANG, SET_CHECK, SET_REFRESH, SET_DELETE, SET_CACHE, SET_DEV, SET_SERVER, SET_UPDATE,
       SET_ABOUT, SET_COUNT };

static void row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    (void)ctx; (void)marked;
    static const StringId names[SET_COUNT] = {
        STR_LANGUAGE, STR_CHECK_ON_START, STR_REFRESH_EVERY, STR_DELETE_AFTER, STR_CLEAR_CACHE, STR_DEVBUILDS,
        STR_SERVER, STR_UPDATE_APP, STR_ABOUT
    };
    snprintf(label, ln, "%s", tr(names[i]));
    if (i == SET_CHECK) snprintf(right, rn, "%s", tr(g_config.checkOnStart ? STR_ON : STR_OFF));
    if (i == SET_REFRESH) {
        if (g_config.refresh) snprintf(right, rn, "%d s", g_config.refresh);
        else snprintf(right, rn, "%s", tr(STR_ONLY_ON_START));
    }
    if (i == SET_DELETE) snprintf(right, rn, "%s", tr(g_config.deleteCia ? STR_ON : STR_OFF));
    if (i == SET_DEV) snprintf(right, rn, "%s", tr(g_config.devbuilds ? STR_ON : STR_OFF));
}

static Icon icon(void *ctx, int i)
{
    (void)ctx;
    static const Icon icons[SET_COUNT] = {
        ICON_LANG, ICON_BELL, ICON_UPDATE, ICON_TRASH, ICON_TRASH, ICON_FLASK, ICON_GLOBE, ICON_UPDATE,
        ICON_INFO
    };
    return icons[i];
}

static void top(void *ctx, int sel)
{
    ui_title(ICON_GEAR, tr(STR_SETTINGS));
    ui_panel(20, 62, 360, 150);
    if (sel >= 0) {
        ui_icon(icon(ctx, sel), 200, 96, 40, ui_icon_color(icon(ctx, sel)));
        char label[96] = "", right[16] = "";
        bool marked = false;
        row(ctx, sel, label, sizeof(label), right, sizeof(right), &marked);
        ui_text_center(200, 126, 0.6f, COL_TEXT, label);
        if (sel == SET_SERVER) ui_text_fit(32, 156, 336, 0.45f, COL_DIM, g_config.server);
        else if (right[0]) ui_text_center(200, 154, 0.55f, COL_ACCENT, right);
    }
    ui_text_center(200, 188, 0.42f, COL_DIM, "Iker's Hub " APP_VERSION);
}

void screen_settings(void)
{
    int sel = 0;
    while (!g_quit) {
        UiList list = { .title = tr(STR_SETTINGS), .hint = tr(STR_HINT_MENU), .count = SET_COUNT,
                        .sel = sel, .row = row, .icon = icon, .top = top };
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
        case SET_REFRESH: {
            static const int choices[] = { 5, 15, 60, 0 };
            int next = 0;
            for (int i = 0; i < 4; i++)
                if (choices[i] == g_config.refresh) next = (i + 1) % 4;
            g_config.refresh = choices[next];
            config_save();
            break;
        }
        case SET_CACHE: {
            char text[96];
            snprintf(text, sizeof(text), "%s %d", tr(STR_CACHE_CLEARED), images_clear_cache());
            ui_message(tr(STR_CLEAR_CACHE), text);
            break;
        }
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
            store_refresh(false);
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
