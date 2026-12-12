/* Games and Apps: the catalog, installing from it and update notices. */
#include "app.h"
#include "config.h"
#include "core/util.h"
#include "fsutil.h"
#include "i18n.h"
#include "install.h"
#include "net.h"
#include "ui.h"

#include <ctype.h>

static Catalog catalog;
static bool loaded;

static bool load_catalog(bool quiet)
{
    char url[URL_LEN + 32], error[300], *json = NULL;
    size_t n = strlen(g_config.server);
    while (n && g_config.server[n - 1] == '/') n--;
    snprintf(url, sizeof(url), "%.*s/api/catalog.json", (int)n, g_config.server);
    if (!net_get_text(url, tr(STR_LOADING), &json, error, sizeof(error))) {
        if (!quiet) ui_error(error);
        return false;
    }
    Catalog fresh;
    bool ok = catalog_parse(json, &fresh);
    free(json);
    if (!ok) {
        if (!quiet) ui_error("catalog.json");
        return false;
    }
    catalog_free(&catalog);
    catalog = fresh;
    loaded = true;
    return true;
}

static bool has_update(const Item *item, const Installed **which)
{
    const Installed *e = installed_find(item->id);
    if (!e || !item->version[0] || !e->version[0] || !strcmp(e->version, item->version)) return false;
    if (!installed_present(e)) return false;
    if (which) *which = e;
    return true;
}

static bool install_item(const Item *item, bool cia)
{
    const Download *download = cia ? &item->cia : &item->dsx;
    if (!download->url[0]) {
        ui_error(tr(STR_NO_DOWNLOAD));
        return false;
    }
    char safe[128], name[160], path[PATH_LEN], error[300];
    utf8_copy(safe, sizeof(safe), item->name);
    sanitize_filename(safe);
    if (!safe[0]) snprintf(safe, sizeof(safe), "%s", item->id);
    snprintf(name, sizeof(name), "%s.%s", safe, cia ? "cia" : "3dsx");

    Installed entry = { 0 };
    const Installed *old = installed_find(item->id);
    fs_join(path, sizeof(path), cia ? DOWNLOAD_DIR : "sdmc:/3ds", name);
    if (!cia) {
        /* keep the same file when updating, and never replace someone else's */
        if (old && !strcmp(old->format, "3dsx") && old->path[0])
            snprintf(path, sizeof(path), "%s", old->path);
        else if (!fs_unique("sdmc:/3ds", name, path, sizeof(path)))
            return false;
    }

    if (!net_download(download->url, path, item->name, NULL, 0, error, sizeof(error))) {
        ui_error(error);
        return false;
    }
    utf8_copy(entry.id, sizeof(entry.id), item->id);
    utf8_copy(entry.name, sizeof(entry.name), item->name);
    utf8_copy(entry.version, sizeof(entry.version), item->version);
    snprintf(entry.format, sizeof(entry.format), "%s", cia ? "cia" : "3dsx");

    if (cia) {
        bool ok = install_cia(path, &entry.titleId);
        if (!ok || g_config.deleteCia) remove(path);
        if (!ok) return false;
    } else {
        snprintf(entry.path, sizeof(entry.path), "%s", path);
    }
    installed_put(&entry);
    if (cia && is_own_title(entry.titleId)) {
        ui_message(item->name, tr(STR_RESTART));
        aptSetChainloaderToSelf();
        g_quit = true;
    }
    return true;
}

/* ---- detail page ---- */

enum { ACT_CIA, ACT_3DSX, ACT_OPEN, ACT_FORGET };

typedef struct {
    const Item *item;
    int actions[4];
    int count;
} Detail;

static void detail_row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    static const StringId names[] = { STR_INSTALL_CIA, STR_DOWNLOAD_3DSX, STR_OPEN_APP, STR_FORGET };
    Detail *d = ctx;
    int action = d->actions[i];
    snprintf(label, ln, "%s", tr(names[action]));
    const Download *file = action == ACT_CIA ? &d->item->cia : action == ACT_3DSX ? &d->item->dsx : NULL;
    if (file && file->size) ui_format_size(file->size, right, rn);
    (void)marked;
}

static void item_info(const Item *item)
{
    char line[200];
    const Installed *e = installed_find(item->id);
    ui_header(item->name);
    snprintf(line, sizeof(line), "%s: %s", tr(STR_BY), item->author[0] ? item->author : "?");
    ui_text_fit(10, 34, 380, 0.48f, COL_DIM, line);
    if (item->version[0]) {
        snprintf(line, sizeof(line), "%s: %s", tr(STR_VERSION), item->version);
        ui_text_fit(10, 50, 250, 0.48f, COL_DIM, line);
    }
    const Installed *old = NULL;
    if (has_update(item, &old)) ui_text(290, 50, 0.48f, COL_WARN, tr(STR_UPDATE_AVAILABLE));
    else if (e && installed_present(e)) ui_text(290, 50, 0.48f, COL_OK, tr(STR_INSTALLED));
    ui_rect(10, 70, 380, 1, COL_PANEL);
    ui_text_wrap(10, 78, 380, 0.48f, COL_TEXT, item->description);
}

static void detail_top(void *ctx, int sel)
{
    (void)sel;
    item_info(((Detail *)ctx)->item);
}

static void show_item(const Item *item)
{
    int sel = 0;
    while (!g_quit) {
        Detail d = { item, { 0 }, 0 };
        const Installed *e = installed_find(item->id);
        if (item->cia.url[0]) d.actions[d.count++] = ACT_CIA;
        if (item->dsx.url[0]) d.actions[d.count++] = ACT_3DSX;
        if (e && e->titleId && installed_present(e) && !envIsHomebrew()) d.actions[d.count++] = ACT_OPEN;
        if (e) d.actions[d.count++] = ACT_FORGET;

        UiList list = { .title = item->name, .hint = tr(STR_HINT_MENU), .count = d.count,
                        .sel = sel, .ctx = &d, .row = detail_row, .top = detail_top };
        u32 key = ui_list_run(&list);
        if (key == KEY_B || key == 0) return;
        if (key != KEY_A) continue;
        sel = list.sel;
        switch (d.actions[sel]) {
        case ACT_CIA:
        case ACT_3DSX:
            if (install_item(item, d.actions[sel] == ACT_CIA) && !g_quit)
                ui_message(item->name, tr(STR_DONE));
            break;
        case ACT_OPEN:
            aptSetChainloader(e->titleId, (e->titleId >> 32) & 0x8000 ? MEDIATYPE_NAND : MEDIATYPE_SD);
            g_quit = true;
            break;
        case ACT_FORGET:
            installed_remove(item->id);
            sel = 0;
            break;
        }
    }
}

/* ---- lists ---- */

typedef struct {
    int map[1000];
    int count;
} View;

static View view;

static bool contains(const char *text, const char *wanted)
{
    if (!wanted[0]) return true;
    for (; *text; text++) {
        size_t i = 0;
        while (wanted[i] && tolower((unsigned char)text[i]) == tolower((unsigned char)wanted[i])) i++;
        if (!wanted[i]) return true;
    }
    return false;
}

static void build_view(int type, bool official, const char *search)
{
    view.count = 0;
    for (int i = 0; i < catalog.count; i++) {
        const Item *item = &catalog.items[i];
        if (item->type == type && item->official == official &&
            (contains(item->name, search) || contains(item->author, search)))
            view.map[view.count++] = i;
    }
}

static void view_row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    (void)ctx;
    const Item *item = &catalog.items[view.map[i]];
    snprintf(label, ln, "%s", item->name);
    if (has_update(item, NULL)) {
        snprintf(right, rn, "%s", tr(STR_UPDATE_AVAILABLE));
        *marked = true;
    } else if (installed_find(item->id)) {
        snprintf(right, rn, "%s", tr(STR_INSTALLED));
    }
}

static void view_top(void *ctx, int sel)
{
    if (sel >= 0) item_info(&catalog.items[view.map[sel]]);
    else ui_header((const char *)ctx);
}

static void show_list(int type, bool official)
{
    char search[64] = "", title[128];
    int sel = 0;
    while (!g_quit) {
        build_view(type, official, search);
        snprintf(title, sizeof(title), "%s - %s%s%s", tr(type ? STR_APPS : STR_GAMES),
                 tr(official ? STR_IKERS : STR_ONLINE), search[0] ? ": " : "", search);
        UiList list = { .title = title, .hint = tr(STR_HINT_STORE), .count = view.count,
                        .sel = sel, .ctx = title, .row = view_row, .top = view_top };
        u32 key = ui_list_run(&list);
        sel = list.sel;
        if (key == 0) return;
        if (key == KEY_B) {
            if (!search[0]) return;
            search[0] = 0;
            sel = 0;
        } else if (key == KEY_A) {
            show_item(&catalog.items[view.map[sel]]);
        } else if (key == KEY_Y) {
            if (!ui_keyboard(tr(STR_SEARCH), search, search, sizeof(search))) search[0] = 0;
            sel = 0;
        } else if (key == KEY_SELECT) {
            load_catalog(false);
        }
    }
}

void screen_store(int type)
{
    while (!g_quit) {
        const char *options[] = { tr(STR_IKERS), tr(STR_ONLINE) };
        int choice = ui_menu(tr(type ? STR_APPS : STR_GAMES), options, 2);
        if (choice < 0) return;
        if (loaded || load_catalog(false)) show_list(type, choice == 0);
    }
}

/* ---- update pop-up ---- */

void screen_startup_updates(void)
{
    if (!net_connected() || !load_catalog(true)) return;
    static int pending[1000];
    int count = 0;
    for (int i = 0; i < catalog.count; i++)
        if (has_update(&catalog.items[i], NULL)) pending[count++] = i;
    if (!count) return;

    char text[800];
    size_t used = 0;
    for (int i = 0; i < count && i < 6; i++)
        used += snprintf(text + used, sizeof(text) - used, "- %s  (%s)\n",
                         catalog.items[pending[i]].name, catalog.items[pending[i]].version);
    if (count > 6) snprintf(text + used, sizeof(text) - used, "+%d", count - 6);

    u32 key = ui_dialog(tr(STR_UPDATES_TITLE), text, tr(STR_HINT_UPDATES), KEY_A | KEY_B | KEY_Y);
    if (key == KEY_A) {
        for (int i = 0; i < count && !g_quit; i++) {
            const Item *item = &catalog.items[pending[i]];
            const Installed *e = installed_find(item->id);
            if (e) install_item(item, !strcmp(e->format, "cia"));
        }
        if (!g_quit) ui_message(tr(STR_UPDATES_TITLE), tr(STR_DONE));
    } else if (key == KEY_Y) {
        view.count = count;
        memcpy(view.map, pending, count * sizeof(int));
        int sel = 0;
        while (!g_quit) {
            UiList list = { .title = tr(STR_UPDATES_TITLE), .hint = tr(STR_HINT_MENU),
                            .count = view.count, .sel = sel, .ctx = (void *)tr(STR_UPDATES_TITLE),
                            .row = view_row, .top = view_top };
            u32 pressed = ui_list_run(&list);
            if (pressed == KEY_B || pressed == 0) break;
            sel = list.sel;
            if (pressed == KEY_A) show_item(&catalog.items[view.map[sel]]);
        }
    }
}
