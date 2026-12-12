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

#define CACHE_PATH APP_DIR "/catalog.json"
#define STACK_SIZE (128 * 1024)
#define RETRIES 3

/* The thread only downloads. Everything else happens on the main thread, at
   points where no screen holds a pointer into the catalog. */
static Thread worker;
static char workerUrl[URL_LEN + 32];
static char *workerJson;
static bool workerInterrupted, workerDone;

static bool wanted;    /* a refresh has to start */
static bool announce;  /* show the update pop-up when fresh data arrives */
static bool arrived;   /* fresh data came and the pop-up is still to be shown */
static int failures;
static u64 retryAt;
static aptHookCookie hook;

static void catalog_url(char *url, size_t size)
{
    size_t n = strlen(g_config.server);
    while (n && g_config.server[n - 1] == '/') n--;
    snprintf(url, size, "%.*s/api/catalog.json", (int)n, g_config.server);
}

static bool use_json(const char *json)
{
    Catalog fresh;
    if (!catalog_parse(json, &fresh)) return false;
    catalog_free(&catalog);
    catalog = fresh;
    loaded = true;
    return true;
}

static void fetch_in_background(void *arg)
{
    (void)arg;
    net_fetch_quiet(workerUrl, &workerJson, &workerInterrupted);
    __atomic_store_n(&workerDone, true, __ATOMIC_SEQ_CST);
}

static bool finished(void)
{
    return worker && __atomic_load_n(&workerDone, __ATOMIC_SEQ_CST);
}

static void start_worker(void)
{
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    catalog_url(workerUrl, sizeof(workerUrl));
    workerDone = false;
    wanted = false;
    /* lower priority than the interface, so it never makes it stutter */
    worker = threadCreate(fetch_in_background, NULL, STACK_SIZE, priority + 1, -2, false);
}

/* Takes in a finished download and starts a pending one. */
static void store_poll(void)
{
    if (finished()) {
        threadJoin(worker, U64_MAX);
        threadFree(worker);
        worker = NULL;
        char url[sizeof(workerUrl)];
        catalog_url(url, sizeof(url));
        if (strcmp(url, workerUrl)) {
            wanted = true; /* the server was changed meanwhile */
        } else if (workerJson && use_json(workerJson)) {
            write_file_atomic(CACHE_PATH, workerJson);
            arrived = announce;
            announce = false;
            failures = 0;
        } else if (workerInterrupted) {
            wanted = true;
        } else if (++failures < RETRIES) {
            /* just after waking up the wifi may not be back yet */
            wanted = true;
            retryAt = osGetTime() + 8000;
        }
        free(workerJson);
        workerJson = NULL;
    }
    if (wanted && !worker && osGetTime() >= retryAt) start_worker();
}

static bool store_idle(void *ctx)
{
    (void)ctx;
    return finished() || (wanted && !worker && osGetTime() >= retryAt);
}

void store_refresh(bool popup)
{
    wanted = true;
    announce |= popup;
    failures = 0;
    retryAt = 0;
    store_poll();
}

static void on_apt(APT_HookType type, void *param)
{
    (void)param;
    /* coming back from the HOME menu or from sleep counts as entering again */
    if (type == APTHOOK_ONRESTORE || type == APTHOOK_ONWAKEUP) {
        wanted = true;
        announce = g_config.checkOnStart;
        failures = 0;
        retryAt = osGetTime() + 3000;
    }
}

void store_start(void)
{
    char *saved = read_file_text(CACHE_PATH, 4 * 1024 * 1024);
    if (saved) use_json(saved);
    free(saved);
    aptHook(&hook, on_apt, NULL);
    store_refresh(g_config.checkOnStart);
}

bool store_home_idle(void *ctx)
{
    return arrived || store_idle(ctx);
}

void store_home(void)
{
    store_poll();
    if (arrived) {
        arrived = false;
        screen_startup_updates();
    }
}

void store_stop(void)
{
    aptUnhook(&hook);
    net_stop_background();
    if (worker) {
        threadJoin(worker, U64_MAX);
        threadFree(worker);
        worker = NULL;
        free(workerJson);
        workerJson = NULL;
    }
}

/* Waiting for the first catalog ever. false if the user gives up. */
static bool wait_for_worker(void)
{
    while (worker && !finished() && !g_quit) {
        ui_status(tr(STR_LOADING), workerUrl);
        hidScanInput();
        if (hidKeysDown() & KEY_B) return false;
    }
    store_poll();
    return true;
}

static bool load_catalog(void)
{
    char url[URL_LEN + 32], error[300], *json = NULL;
    catalog_url(url, sizeof(url));
    if (!net_get_text(url, tr(STR_LOADING), &json, error, sizeof(error))) {
        ui_error(error);
        return false;
    }
    bool ok = use_json(json);
    if (ok) write_file_atomic(CACHE_PATH, json);
    else ui_error("catalog.json");
    free(json);
    return ok;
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
        utf8_copy(entry.path, sizeof(entry.path), path);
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

static Icon kind_icon(const Item *item)
{
    return item->type ? ICON_APPS : ICON_GAME;
}

static void item_info(const Item *item)
{
    char line[96], size[24];
    const Installed *e = installed_find(item->id), *old = NULL;
    ui_dots(22);
    ui_panel(12, 30, 376, 188);
    ui_round(22, 40, 44, 44, 8, ui_icon_color(kind_icon(item)));
    ui_round(25, 43, 38, 38, 6, RGB(0xfa, 0xf7, 0xe8));
    ui_icon(kind_icon(item), 44, 62, 28, ui_icon_color(kind_icon(item)));
    ui_text_fit(76, 40, 300, 0.66f, COL_TEXT, item->name);
    ui_text_fit(76, 64, 300, 0.45f, COL_DIM, item->author[0] ? item->author : "?");

    ui_badge(22, 92, 66, tr(STR_VERSION));
    ui_text_fit(94, 91, 130, 0.45f, COL_TEXT, item->version[0] ? item->version : "-");
    const Download *file = item->cia.url[0] ? &item->cia : &item->dsx;
    if (file->size) ui_format_size(file->size, size, sizeof(size));
    else snprintf(size, sizeof(size), "-");
    ui_badge(232, 92, 60, tr(STR_SIZE));
    ui_text_fit(298, 91, 84, 0.45f, COL_TEXT, size);
    snprintf(line, sizeof(line), "%s", "");
    if (has_update(item, &old)) snprintf(line, sizeof(line), "%s (%s %s)", tr(STR_UPDATE_AVAILABLE), tr(STR_YOU_HAVE), old->version);
    else if (e && installed_present(e)) snprintf(line, sizeof(line), "%s", tr(STR_INSTALLED));
    if (line[0]) ui_text_fit(22, 111, 356, 0.45f, old ? COL_ORANGE : COL_GREEN, line);
    ui_text_wrap(22, 130, 356, 0.45f, COL_TEXT, item->description);
}

static void detail_top(void *ctx, int sel)
{
    (void)sel;
    item_info(((Detail *)ctx)->item);
}

static Icon detail_icon(void *ctx, int i)
{
    static const Icon icons[] = { ICON_CUBE, ICON_DOWNLOAD, ICON_PLAY, ICON_TRASH };
    return icons[((Detail *)ctx)->actions[i]];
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
                        .sel = sel, .ctx = &d, .row = detail_row, .icon = detail_icon, .top = detail_top };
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
    else ui_title(ICON_NONE, (const char *)ctx);
}

static Icon view_icon(void *ctx, int i)
{
    (void)ctx;
    return kind_icon(&catalog.items[view.map[i]]);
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
                        .sel = sel, .ctx = title, .row = view_row, .icon = view_icon,
                        .top = view_top, .action = tr(STR_FIND), .idle = store_idle };
        u32 key = ui_list_run(&list);
        sel = list.sel;
        if (key == 0) return;
        if (key == UI_IDLE) {
            store_poll();
        } else if (key == KEY_B) {
            if (!search[0]) return;
            search[0] = 0;
            sel = 0;
        } else if (key == KEY_A) {
            show_item(&catalog.items[view.map[sel]]);
        } else if (key == KEY_Y) {
            if (!ui_keyboard(tr(STR_SEARCH), search, search, sizeof(search))) search[0] = 0;
            sel = 0;
        } else if (key == KEY_SELECT) {
            load_catalog();
        }
    }
}

static void source_top(void *ctx, int sel)
{
    int type = *(int *)ctx;
    ui_title(type ? ICON_APPS : ICON_GAME, tr(type ? STR_APPS : STR_GAMES));
    ui_panel(24, 74, 352, 104);
    ui_icon(sel ? ICON_GLOBE : ICON_STAR, 200, 104, 34, ui_icon_color(sel ? ICON_GLOBE : ICON_STAR));
    ui_text_center(200, 132, 0.52f, COL_TEXT, tr(sel ? STR_ONLINE_HELP : STR_IKERS_HELP));
}

void screen_store(int type)
{
    int sel = 0;
    while (!g_quit) {
        UiGrid grid = { .choices = { { tr(STR_IKERS), ICON_STAR }, { tr(STR_ONLINE), ICON_GLOBE } },
                        .count = 2, .sel = sel, .ctx = &type, .top = source_top, .idle = store_idle };
        int choice = ui_grid(&grid);
        if (choice == UI_GRID_IDLE) {
            sel = grid.sel;
            store_poll();
            continue;
        }
        if (choice < 0) return;
        sel = choice;
        store_poll();
        if (!loaded && !wait_for_worker()) continue;
        if (loaded || load_catalog()) show_list(type, choice == 0);
    }
}

/* ---- update pop-up ---- */

void screen_startup_updates(void)
{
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

    u32 key = ui_dialog(tr(STR_UPDATES_TITLE), text, tr(STR_UPDATE_ALL), tr(STR_VIEW), tr(STR_LATER));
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
                            .row = view_row, .icon = view_icon, .top = view_top };
            u32 pressed = ui_list_run(&list);
            if (pressed == KEY_B || pressed == 0) break;
            sel = list.sel;
            if (pressed == KEY_A) show_item(&catalog.items[view.map[sel]]);
        }
    }
}
