/* Games and Apps: the catalog, installing from it and update notices. */
#include "app.h"
#include "config.h"
#include "core/util.h"
#include "fsutil.h"
#include "i18n.h"
#include "images.h"
#include "net.h"
#include "queue.h"
#include "ui.h"

#include <ctype.h>

static Catalog catalog;
static bool loaded;

#define CACHE_PATH APP_DIR "/catalog.json"
#define STACK_SIZE (128 * 1024)
/* The server is asked every few seconds (a setting) while the console is being
   used, and rarely once it has been left alone. */
#define IDLE_PERIOD_MS 45000
#define IDLE_AFTER_MS 60000 /* without a button or a touch */
#define TAG_SIZE 96

/* The thread only downloads. Everything else happens on the main thread, at
   points where no screen holds a pointer into the catalog. */
static Thread worker;
static char workerUrl[URL_LEN + 32];
static char *workerJson;
static char workerTag[TAG_SIZE];
static FetchResult workerResult;
static bool workerDone;

static char *current;       /* the text of the catalog in use */
static char tag[TAG_SIZE];  /* the server's mark for it */
static char tagUrl[URL_LEN + 32];

static bool wanted;    /* a refresh was asked for: it does not wait for downloads */
static bool fresh;     /* a different catalog is waiting to be applied */
static bool announce;  /* show the update pop-up when the server answers */
static bool arrived;   /* it answered and the pop-up is still to be shown */
static u64 nextAt;    /* the soonest a wanted check can be */
static u64 answeredAt; /* when the last one ended */
static u64 lastInput;
static aptHookCookie hook;

static void catalog_url(char *url, size_t size)
{
    size_t n = strlen(g_config.server);
    while (n && g_config.server[n - 1] == '/') n--;
    snprintf(url, size, "%.*s/api/catalog.json", (int)n, g_config.server);
}

static bool has_update(const Item *item, const Installed **which);

/* Says, without interrupting, what has a new version since the list in use. */
static void notice_updates(const Catalog *next)
{
    int count = 0;
    const char *first = NULL;
    for (int i = 0; i < next->count; i++) {
        const Item *item = &next->items[i];
        if (!has_update(item, NULL)) continue;
        for (int k = 0; k < catalog.count; k++) {
            const Item *old = &catalog.items[k];
            if (strcmp(old->id, item->id)) continue;
            /* no version before means the server had not looked yet */
            if (old->version[0] && strcmp(old->version, item->version)) {
                if (!count++) first = item->name;
            }
            break;
        }
    }
    if (!count) return;
    char text[128];
    if (count == 1) snprintf(text, sizeof(text), "%s: %s", tr(STR_NEW_UPDATE), first);
    else snprintf(text, sizeof(text), "%d %s", count, tr(STR_NEW_UPDATES));
    ui_toast(text);
}

/* Takes ownership of json. */
static bool use_json(char *json)
{
    Catalog parsed;
    if (!catalog_parse(json, &parsed)) {
        free(json);
        return false;
    }
    if (loaded) notice_updates(&parsed);
    catalog_free(&catalog);
    catalog = parsed;
    loaded = true;
    free(current);
    current = json;
    return true;
}

static void fetch_in_background(void *arg)
{
    (void)arg;
    workerResult = net_fetch_tagged(workerUrl, workerTag, sizeof(workerTag), &workerJson);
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
    snprintf(workerTag, sizeof(workerTag), "%s", strcmp(workerUrl, tagUrl) ? "" : tag);
    workerDone = false;
    wanted = false;
    /* lower priority than the interface, so it never makes it stutter */
    worker = threadCreate(fetch_in_background, NULL, STACK_SIZE, priority + 1, -2, false);
}

static void answered(void)
{
    if (announce) arrived = true;
    announce = false;
}

static void remember_tag(void)
{
    snprintf(tag, sizeof(tag), "%s", workerTag);
    snprintf(tagUrl, sizeof(tagUrl), "%s", workerUrl);
}

/* Takes in a finished request and starts the next one. It never touches the
   catalog, so it is safe from any screen's idle check. */
static void tick(void)
{
    u64 now = osGetTime();
    if (hidKeysDown() | hidKeysHeld()) lastInput = now;
    if (finished()) {
        threadJoin(worker, U64_MAX);
        threadFree(worker);
        worker = NULL;
        answeredAt = now;
        char url[sizeof(workerUrl)];
        catalog_url(url, sizeof(url));
        if (strcmp(url, workerUrl)) {
            wanted = true; /* the server was changed meanwhile */
            nextAt = 0;
        } else if (workerResult == FETCH_NEW && (!current || strcmp(current, workerJson))) {
            fresh = true;
            return; /* workerJson stays until store_poll applies it */
        } else if (workerResult == FETCH_NEW) {
            remember_tag();
            answered();
        } else if (workerResult == FETCH_SAME) {
            answered();
        } else if (workerResult == FETCH_INTERRUPTED) {
            wanted = true;
            nextAt = 0;
        }
        free(workerJson);
        workerJson = NULL;
    }
    if (worker || fresh || now < nextAt) return;
    u64 gap = (u64)g_config.refresh * 1000;
    if (now - lastInput >= IDLE_AFTER_MS && gap < IDLE_PERIOD_MS) gap = IDLE_PERIOD_MS;
    /* the periodic check does not interrupt a download that is going on */
    if (wanted || (g_config.refresh && now >= answeredAt + gap && !queue_busy())) start_worker();
}

/* For the points where no screen holds a pointer into the catalog. */
static void store_poll(void)
{
    tick();
    if (!fresh) return;
    fresh = false;
    char *json = workerJson;
    workerJson = NULL;
    if (use_json(json)) {
        write_file_atomic(CACHE_PATH, current);
        remember_tag();
        answered();
    }
}

static bool store_idle(void *ctx)
{
    (void)ctx;
    tick();
    return fresh;
}

void store_refresh(bool popup)
{
    wanted = true;
    announce |= popup;
    nextAt = 0;
    store_poll();
}

static void on_apt(APT_HookType type, void *param)
{
    (void)param;
    /* coming back from the HOME menu or from sleep counts as entering again */
    if (type == APTHOOK_ONRESTORE || type == APTHOOK_ONWAKEUP) {
        wanted = true;
        announce = g_config.checkOnStart;
        nextAt = osGetTime() + 3000;
    }
}

void store_start(void)
{
    char *saved = read_file_text(CACHE_PATH, 4 * 1024 * 1024);
    if (saved) use_json(saved);
    aptHook(&hook, on_apt, NULL);
    lastInput = osGetTime();
    store_refresh(g_config.checkOnStart);
}

/* For the screens of the catalog: new data or a finished download. */
static bool lists_idle(void *ctx)
{
    return store_idle(ctx) || queue_pending();
}

static void lists_poll(void)
{
    queue_poll();
    store_poll();
}

/* The detail page holds an item, so the catalog must not change under it. */
static bool detail_idle(void *ctx)
{
    (void)ctx;
    return queue_pending();
}

bool store_home_idle(void *ctx)
{
    return arrived || lists_idle(ctx) || update_check_ready();
}

void store_home(void)
{
    update_check_poll();
    if (g_quit) return;
    lists_poll();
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
    }
    free(workerJson);
    free(current);
    workerJson = current = NULL;
    fresh = false;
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
    if (ok) {
        write_file_atomic(CACHE_PATH, current);
        tag[0] = 0;
    } else {
        ui_error("catalog.json");
    }
    return ok;
}

static bool has_update(const Item *item, const Installed **which)
{
    const Installed *e = installed_find(item->id);
    if (!e || !item->version[0] || !e->version[0] || !strcmp(e->version, item->version)) return false;
    /* an older one was chosen knowing about this one */
    if (!strcmp(e->skip, item->version)) return false;
    if (!installed_present(e)) return false;
    if (which) *which = e;
    return true;
}

static void start_download(const Item *item, bool cia)
{
    if (!queue_add(item, cia)) return;
    if (ui_dialog(item->name, tr(STR_QUEUE_ADDED), tr(STR_KEEP_BROWSING), tr(STR_SEE_QUEUE), NULL) == KEY_Y)
        screen_queue();
}

/* ---- detail page ---- */

enum { ACT_QUEUE, ACT_CIA, ACT_3DSX, ACT_OPEN, ACT_VERSIONS, ACT_SHOTS, ACT_NOTES, ACT_FAVORITE,
       ACT_FORGET, ACT_COUNT };

typedef struct {
    const Item *item;
    int actions[ACT_COUNT];
    int count;
} Detail;

static void detail_row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    static const StringId names[] = { STR_SEE_QUEUE, STR_INSTALL_CIA, STR_DOWNLOAD_3DSX, STR_OPEN_APP,
                                      STR_VERSIONS, STR_SHOTS, STR_NOTES, STR_FAVORITE_ADD, STR_FORGET };
    Detail *d = ctx;
    int action = d->actions[i];
    snprintf(label, ln, "%s", tr(action == ACT_FAVORITE && favorite_is(d->item->id)
                                     ? STR_FAVORITE_REMOVE : names[action]));
    const Download *file = action == ACT_CIA ? &d->item->cia : action == ACT_3DSX ? &d->item->dsx : NULL;
    if (file && file->size) ui_format_size(file->size, right, rn);
    Job job;
    if (action == ACT_QUEUE && queue_get(queue_find(d->item->id), &job)) {
        if (job.state == JOB_ACTIVE && job.total)
            snprintf(right, rn, "%u%%", (unsigned)(job.done * 100 / job.total));
        else
            snprintf(right, rn, "%s", tr(job.state == JOB_FAILED ? STR_ERROR : STR_QUEUED));
        *marked = true;
    }
}

static int shot_count(const Item *item)
{
    int n = 0;
    while (n < MAX_SHOTS && item->shots[n]) n++;
    return n;
}

static void show_shots(const Item *item)
{
    int count = shot_count(item), at = 0;
    while (!g_quit && count) {
        ui_begin();
        ui_top_plain();
        C2D_Image picture;
        bool failed = false;
        if (images_get(item->shots[at], &picture, &failed)) ui_image(picture, 0, 0, 400, 240);
        else ui_text_center(200, 108, 0.55f, COL_DIM, tr(failed ? STR_NO_IMAGE : STR_LOADING));
        ui_bottom();
        ui_text_center(160, 12, 0.52f, COL_TEXT, item->name);
        char position[24];
        snprintf(position, sizeof(position), "%d/%d", at + 1, count);
        ui_text_center(160, 40, 0.55f, COL_DIM, position);
        if (count > 1) {
            ui_button(60, 80, 200, 40, tr(STR_PREVIOUS), ICON_NONE, false);
            ui_button(60, 140, 200, 40, tr(STR_NEXT), ICON_NONE, false);
        }
        ui_tabs(tr(STR_BACK), NULL);
        ui_end();

        hidScanInput();
        u32 down = hidKeysDown();
        if ((down & (KEY_RIGHT | KEY_R | KEY_A)) || ui_touched(down, 60, 140, 200, 40))
            at = (at + 1) % count;
        if ((down & (KEY_LEFT | KEY_L)) || ui_touched(down, 60, 80, 200, 40))
            at = (at + count - 1) % count;
        if ((down & KEY_B) || ui_tab_touched(down) == 1) return;
    }
}

static Icon kind_icon(const Item *item)
{
    return item->type ? ICON_APPS : ICON_GAME;
}

static const char *const categoryKeys[] = {
    "action", "adventure", "platform", "puzzle", "racing", "rpg", "strategy", "sports",
    "emulator", "utility", "media", "other"
};
#define CATEGORY_COUNT ((int)(sizeof(categoryKeys) / sizeof(categoryKeys[0])))

static StringId category_name(int i) { return (StringId)(STR_CAT_ACTION + i); }

static void item_info(const Item *item)
{
    char line[160], size[24];
    const Installed *e = installed_find(item->id), *old = NULL;
    ui_dots(22);
    ui_panel(12, 30, 376, 188);
    ui_round(22, 40, 44, 44, 8, ui_icon_color(kind_icon(item)));
    ui_round(25, 43, 38, 38, 6, RGB(0xfa, 0xf7, 0xe8));
    C2D_Image picture;
    if (images_get(item->icon, &picture, NULL)) ui_image(picture, 23, 41, 42, 42);
    else ui_icon(kind_icon(item), 44, 62, 28, ui_icon_color(kind_icon(item)));
    ui_text_fit(76, 40, 300, 0.66f, COL_TEXT, item->name);
    if (item->count)
        snprintf(line, sizeof(line), "%s  -  %lu %s", item->author[0] ? item->author : "?",
                 (unsigned long)item->count, tr(STR_TIMES));
    else
        snprintf(line, sizeof(line), "%s", item->author[0] ? item->author : "?");
    for (int i = 0; i < CATEGORY_COUNT; i++)
        if (!strcmp(item->category, categoryKeys[i])) {
            size_t used = strlen(line);
            snprintf(line + used, sizeof(line) - used, "  -  %s", tr(category_name(i)));
        }
    ui_text_fit(76, 64, 300, 0.45f, COL_DIM, line);
    /* what people on the web think of it */
    uint32_t votes = item->likes + item->dislikes;
    if (votes) {
        snprintf(line, sizeof(line), "%u%% %s (%lu)", (unsigned)((uint64_t)item->likes * 100 / votes),
                 tr(STR_LIKE_IT), (unsigned long)votes);
        ui_text_right(378, 111, 0.45f, item->likes >= item->dislikes ? COL_GREEN : COL_ORANGE, line);
    }

    ui_badge(22, 92, 66, tr(STR_VERSION));
    ui_text_fit(94, 91, 130, 0.45f, COL_TEXT, item->version[0] ? item->version : "-");
    const Download *file = item->cia.url[0] ? &item->cia : &item->dsx;
    if (file->size) ui_format_size(file->size, size, sizeof(size));
    else snprintf(size, sizeof(size), "-");
    ui_badge(232, 92, 60, tr(STR_SIZE));
    ui_text_fit(298, 91, 84, 0.45f, COL_TEXT, size);
    line[0] = 0;
    if (has_update(item, &old)) snprintf(line, sizeof(line), "%s (%s %s)", tr(STR_UPDATE_AVAILABLE), tr(STR_YOU_HAVE), old->version);
    else if (e && installed_present(e)) snprintf(line, sizeof(line), "%s", tr(STR_INSTALLED));
    if (line[0]) ui_text_fit(22, 111, votes ? 220 : 356, 0.45f, old ? COL_ORANGE : COL_GREEN, line);
    ui_text_wrap(22, 130, 356, 0.45f, COL_TEXT, item->description);
}

static void detail_top(void *ctx, int sel)
{
    (void)sel;
    item_info(((Detail *)ctx)->item);
}

static Icon detail_icon(void *ctx, int i)
{
    static const Icon icons[] = { ICON_DOWNLOAD, ICON_CUBE, ICON_DOWNLOAD, ICON_PLAY, ICON_UPDATE,
                                  ICON_FILE, ICON_INFO, ICON_STAR, ICON_TRASH };
    return icons[((Detail *)ctx)->actions[i]];
}

/* ---- other versions ---- */

typedef struct {
    Version list[MAX_VERSIONS];
    int count;
    const Item *item;
} Versions;

static void version_row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    Versions *v = ctx;
    const Installed *e = installed_find(v->item->id);
    snprintf(label, ln, "%s", v->list[i].version);
    if (e && !strcmp(e->version, v->list[i].version)) {
        snprintf(right, rn, "%s", tr(STR_INSTALLED));
        *marked = true;
    } else {
        snprintf(right, rn, "%s", v->list[i].date);
    }
}

static void version_top(void *ctx, int sel)
{
    (void)sel;
    item_info(((Versions *)ctx)->item);
}

static void install_version(const Item *item, const Version *version)
{
    bool cia = version->cia.url[0];
    if (cia && version->dsx.url[0]) {
        const char *formats[] = { tr(STR_INSTALL_CIA), tr(STR_DOWNLOAD_3DSX) };
        int choice = ui_menu(version->version, formats, 2);
        if (choice < 0) return;
        cia = choice == 0;
    }
    Item chosen = *item; /* the pointers are only borrowed */
    utf8_copy(chosen.version, sizeof(chosen.version), version->version);
    chosen.cia = version->cia;
    chosen.dsx = version->dsx;
    if (strcmp(version->version, item->version))
        utf8_copy(chosen.skip, sizeof(chosen.skip), item->version);
    start_download(&chosen, cia);
}

static void show_versions(const Item *item)
{
    static Versions versions;
    char url[URL_LEN + 96], error[300], *json = NULL;
    size_t n = strlen(g_config.server);
    while (n && g_config.server[n - 1] == '/') n--;
    snprintf(url, sizeof(url), "%.*s/api/versions?id=%s", (int)n, g_config.server, item->id);
    if (!net_get_text(url, tr(STR_LOADING), &json, error, sizeof(error))) {
        ui_error(error);
        return;
    }
    versions.item = item;
    versions.count = versions_parse(json, versions.list, MAX_VERSIONS);
    free(json);
    if (versions.count <= 0) {
        ui_message(item->name, tr(STR_NO_VERSIONS));
        return;
    }
    int sel = 0;
    while (!g_quit) {
        UiList list = { .title = tr(STR_VERSIONS), .hint = tr(STR_HINT_MENU), .count = versions.count,
                        .sel = sel, .ctx = &versions, .row = version_row, .top = version_top,
                        .idle = detail_idle };
        u32 key = ui_list_run(&list);
        sel = list.sel;
        if (key == UI_IDLE) queue_poll();
        else if (key == KEY_B || key == 0) return;
        else if (key == KEY_A) install_version(item, &versions.list[sel]);
    }
}

static void show_item(const Item *item)
{
    int sel = 0;
    while (!g_quit) {
        Detail d = { item, { 0 }, 0 };
        const Installed *e = installed_find(item->id);
        if (queue_find(item->id) >= 0) d.actions[d.count++] = ACT_QUEUE;
        if (item->cia.url[0]) d.actions[d.count++] = ACT_CIA;
        if (item->dsx.url[0]) d.actions[d.count++] = ACT_3DSX;
        if (e && e->titleId && installed_present(e) && !envIsHomebrew()) d.actions[d.count++] = ACT_OPEN;
        if (item->hasRepo) d.actions[d.count++] = ACT_VERSIONS;
        if (shot_count(item)) d.actions[d.count++] = ACT_SHOTS;
        if (item->notes) d.actions[d.count++] = ACT_NOTES;
        d.actions[d.count++] = ACT_FAVORITE;
        if (e) d.actions[d.count++] = ACT_FORGET;

        UiList list = { .title = item->name, .hint = tr(STR_HINT_MENU), .count = d.count,
                        .sel = sel, .ctx = &d, .row = detail_row, .icon = detail_icon,
                        .top = detail_top, .idle = detail_idle };
        u32 key = ui_list_run(&list);
        sel = list.sel;
        if (key == UI_IDLE) {
            queue_poll();
            continue;
        }
        if (key == KEY_B || key == 0) return;
        if (key != KEY_A) continue;
        switch (d.actions[sel]) {
        case ACT_QUEUE:
            screen_queue();
            break;
        case ACT_CIA:
        case ACT_3DSX:
            start_download(item, d.actions[sel] == ACT_CIA);
            break;
        case ACT_OPEN:
            aptSetChainloader(e->titleId, (e->titleId >> 32) & 0x8000 ? MEDIATYPE_NAND : MEDIATYPE_SD);
            g_quit = true;
            break;
        case ACT_VERSIONS:
            show_versions(item);
            break;
        case ACT_FAVORITE:
            favorite_toggle(item->id);
            break;
        case ACT_SHOTS:
            show_shots(item);
            break;
        case ACT_NOTES: {
            char title[96];
            snprintf(title, sizeof(title), "%s %s", tr(STR_NOTES), item->version);
            ui_scroll_text(title, item->notes);
            break;
        }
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

/* kept while the app is open */
static int sortMode;
static int showMode;     /* all, installed, with an update, favourites */
static int categoryMode; /* 0 = all, else category i - 1 */

static int in_order(const void *a, const void *b)
{
    const Item *x = &catalog.items[*(const int *)a], *y = &catalog.items[*(const int *)b];
    int order = 0;
    if (sortMode == 1) order = (y->count > x->count) - (y->count < x->count);
    else if (sortMode == 2) order = strcmp(y->updated, x->updated);
    else if (sortMode == 3) {
        /* likes over dislikes, so one single vote does not win */
        long a = (long)x->likes - x->dislikes, b = (long)y->likes - y->dislikes;
        order = (b > a) - (b < a);
    }
    /* the catalog comes by name, which settles the rest */
    return order ? order : *(const int *)a - *(const int *)b;
}

static bool shown(const Item *item)
{
    if (categoryMode && strcmp(item->category, categoryKeys[categoryMode - 1])) return false;
    if (showMode == 1) {
        const Installed *e = installed_find(item->id);
        return e && installed_present(e);
    }
    if (showMode == 2) return has_update(item, NULL);
    if (showMode == 3) return favorite_is(item->id);
    return true;
}

static void filter_menu(void)
{
    static const StringId sorts[] = { STR_SORT_NAME, STR_SORT_POPULAR, STR_SORT_RECENT, STR_SORT_LIKED };
    static const StringId shows[] = { STR_ALL, STR_ONLY_INSTALLED, STR_ONLY_UPDATES, STR_ONLY_FAVORITES };
    int row = 0;
    while (!g_quit) {
        char rows[3][96];
        snprintf(rows[0], sizeof(rows[0]), "%s: %s", tr(STR_SORT_BY), tr(sorts[sortMode]));
        snprintf(rows[1], sizeof(rows[1]), "%s: %s", tr(STR_SHOW), tr(shows[showMode]));
        snprintf(rows[2], sizeof(rows[2]), "%s: %s", tr(STR_CATEGORY),
                 tr(categoryMode ? category_name(categoryMode - 1) : STR_ALL_CATEGORIES));
        const char *items[] = { rows[0], rows[1], rows[2] };
        /* A changes the value, B goes back to the list */
        row = ui_menu_at(tr(STR_HINT_STORE_FILTERS), items, 3, row);
        if (row < 0) return;
        if (row == 0) sortMode = (sortMode + 1) % 4;
        else if (row == 1) showMode = (showMode + 1) % 4;
        else categoryMode = (categoryMode + 1) % (CATEGORY_COUNT + 1);
    }
}

static void build_view(int type, bool official, const char *search)
{
    view.count = 0;
    for (int i = 0; i < catalog.count; i++) {
        const Item *item = &catalog.items[i];
        if (item->type == type && item->official == official && shown(item) &&
            (contains(item->name, search) || contains(item->author, search)))
            view.map[view.count++] = i;
    }
    qsort(view.map, view.count, sizeof(view.map[0]), in_order);
}

static void view_row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    (void)ctx;
    const Item *item = &catalog.items[view.map[i]];
    snprintf(label, ln, "%s%s", favorite_is(item->id) ? "\xe2\x98\x85 " : "", item->name);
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

static bool view_image(void *ctx, int i, C2D_Image *out)
{
    (void)ctx;
    return images_get(catalog.items[view.map[i]].icon, out, NULL);
}

static void show_list(int type, bool official)
{
    char search[64] = "", title[128], keep[sizeof(((Item *)0)->id)] = "";
    int sel = 0, scroll = 0;
    while (!g_quit) {
        build_view(type, official, search);
        for (int i = 0; keep[0] && i < view.count; i++)
            if (!strcmp(catalog.items[view.map[i]].id, keep)) {
                scroll += i - sel;
                sel = i;
                break;
            }
        if (scroll < 0) scroll = 0;
        keep[0] = 0;
        static const StringId sorts[] = { STR_SORT_NAME, STR_SORT_POPULAR, STR_SORT_RECENT, STR_SORT_LIKED };
        if (search[0])
            snprintf(title, sizeof(title), "%s - %s: %s", tr(type ? STR_APPS : STR_GAMES),
                     tr(official ? STR_IKERS : STR_ONLINE), search);
        else
            snprintf(title, sizeof(title), "%s - %s (%s)", tr(type ? STR_APPS : STR_GAMES),
                     tr(official ? STR_IKERS : STR_ONLINE), tr(sorts[sortMode]));
        if (showMode || categoryMode) {
            size_t used = strlen(title);
            snprintf(title + used, sizeof(title) - used, " *"); /* something is hidden */
        }
        UiList list = { .title = title, .hint = tr(STR_HINT_STORE), .count = view.count,
                        .sel = sel, .scroll = scroll, .ctx = title, .row = view_row, .icon = view_icon,
                        .top = view_top, .action = tr(STR_FIND), .idle = lists_idle,
                        .image = view_image };
        u32 key = ui_list_run(&list);
        sel = list.sel;
        scroll = list.scroll;
        if (key == 0) return;
        if (key == UI_IDLE) {
            if (sel >= 0 && sel < view.count) snprintf(keep, sizeof(keep), "%s", catalog.items[view.map[sel]].id);
            lists_poll();
        } else if (key == KEY_X) {
            filter_menu();
            sel = 0;
            scroll = 0;
        } else if (key == KEY_B) {
            if (!search[0]) return;
            search[0] = 0;
            sel = 0;
        } else if (key == KEY_A) {
            /* by id: the filters may move it, or take it out */
            snprintf(keep, sizeof(keep), "%s", catalog.items[view.map[sel]].id);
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
                        .count = 2, .sel = sel, .ctx = &type, .top = source_top, .idle = lists_idle };
        int choice = ui_grid(&grid);
        if (choice == UI_GRID_IDLE) {
            sel = grid.sel;
            lists_poll();
            continue;
        }
        if (choice < 0) return;
        sel = choice;
        store_poll();
        if (!loaded && !wait_for_worker()) continue;
        if (loaded || load_catalog()) show_list(type, choice == 0);
    }
}

/* ---- the pick of the week, and links to a page ---- */

static const Item *featured_item(void)
{
    for (int i = 0; i < catalog.count; i++)
        if (catalog.items[i].featured) return &catalog.items[i];
    return NULL;
}

const char *store_featured(void)
{
    const Item *item = featured_item();
    return item ? item->name : NULL;
}

void screen_featured(void)
{
    const Item *item = featured_item();
    if (item) show_item(item);
}

static const Item *by_slug(int type, const char *slug)
{
    for (int i = 0; i < catalog.count; i++) {
        const Item *item = &catalog.items[i];
        if (item->type == type && (!strcmp(item->slug, slug) || !strcmp(item->id, slug))) return item;
    }
    return NULL;
}

bool store_open_link(const char *url)
{
    size_t n = strlen(g_config.server);
    while (n && g_config.server[n - 1] == '/') n--;
    if (strncmp(url, g_config.server, n)) return false;
    const char *path = url + n;
    int type;
    if (!strncmp(path, "/juego/", 7)) type = 0, path += 7;
    else if (!strncmp(path, "/app/", 5)) type = 1, path += 5;
    else return false;
    char slug[72];
    size_t length = strcspn(path, "/?#");
    if (!length || length >= sizeof(slug)) return false;
    memcpy(slug, path, length);
    slug[length] = 0;
    store_poll();
    /* it may be newer than the saved list */
    if (!by_slug(type, slug) && !load_catalog()) return true;
    const Item *item = by_slug(type, slug);
    if (item) show_item(item);
    else ui_error(tr(STR_NOT_IN_CATALOG));
    return true;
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
            if (e && !queue_add(item, !strcmp(e->format, "cia"))) break;
        }
        if (queue_count()) screen_queue();
    } else if (key == KEY_Y) {
        view.count = count;
        memcpy(view.map, pending, count * sizeof(int));
        int sel = 0;
        while (!g_quit) {
            UiList list = { .title = tr(STR_UPDATES_TITLE), .hint = tr(STR_HINT_MENU),
                            .count = view.count, .sel = sel, .ctx = (void *)tr(STR_UPDATES_TITLE),
                            .row = view_row, .icon = view_icon, .top = view_top, .image = view_image };
            u32 pressed = ui_list_run(&list);
            if (pressed == KEY_B || pressed == 0) break;
            sel = list.sel;
            if (pressed == KEY_A) show_item(&catalog.items[view.map[sel]]);
        }
    }
}
