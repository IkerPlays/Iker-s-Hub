/* The File Manager: its menu and the SD card browser. */
#include "app.h"
#include "config.h"
#include "core/util.h"
#include "core/zip.h"
#include "fsutil.h"
#include "i18n.h"
#include "install.h"
#include "images.h"
#include "phone.h"
#include "ui.h"

#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#define MAX_ENTRIES 2048
#define MAX_CLIP 256
#define TEXT_LIMIT (64 * 1024)
#define MAX_LINES 2048

typedef struct {
    char *name;
    uint64_t size;
    bool dir, marked;
} Entry;

typedef struct {
    char cwd[PATH_LEN];
    Entry *entries;
    int count;
} Browser;

static char *clip[MAX_CLIP];
static int clipCount;
static bool clipCut;

/* ---- listing ---- */

static int by_name(const void *a, const void *b)
{
    const Entry *x = a, *y = b;
    if (x->dir != y->dir) return x->dir ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

static void clear_entries(Browser *b)
{
    for (int i = 0; i < b->count; i++) free(b->entries[i].name);
    b->count = 0;
}

static void reload(Browser *b)
{
    clear_entries(b);
    DIR *dir = opendir(b->cwd);
    if (!dir) return;
    struct dirent *d;
    while (b->count < MAX_ENTRIES && (d = readdir(dir))) {
        if (!strcmp(d->d_name, ".") || !strcmp(d->d_name, "..")) continue;
        Entry *e = &b->entries[b->count];
        memset(e, 0, sizeof(*e));
        if (!(e->name = strdup(d->d_name))) break;
        e->dir = d->d_type == DT_DIR;
        b->count++;
    }
    closedir(dir);
    qsort(b->entries, b->count, sizeof(Entry), by_name);
}

/* Sizes are read only for rows on screen: stat() is slow on the SD card. */
static uint64_t entry_size(Browser *b, int i)
{
    Entry *e = &b->entries[i];
    if (!e->size && !e->dir) {
        char path[PATH_LEN];
        struct stat st;
        fs_join(path, sizeof(path), b->cwd, e->name);
        if (!stat(path, &st)) e->size = (uint64_t)st.st_size;
    }
    return e->size;
}

static void row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    Browser *b = ctx;
    const Entry *e = &b->entries[i];
    snprintf(label, ln, "%s%s", e->name, e->dir ? "/" : "");
    if (!e->dir) ui_format_size(entry_size(b, i), right, rn);
    *marked = e->marked;
}

static Icon file_icon(const Entry *e)
{
    if (e->dir) return ICON_FOLDER;
    if (has_extension(e->name, ".cia")) return ICON_CUBE;
    if (has_extension(e->name, ".zip")) return ICON_ZIP;
    if (has_extension(e->name, ".3dsx")) return ICON_GAME;
    return ICON_FILE;
}

static Icon icon(void *ctx, int i)
{
    return file_icon(&((Browser *)ctx)->entries[i]);
}

static void top(void *ctx, int sel)
{
    Browser *b = ctx;
    char line[96], size[24];
    const char *folder = strrchr(b->cwd, '/');
    folder = folder && folder[1] ? folder + 1 : tr(STR_SD_CARD);
    ui_title(ICON_FOLDER, folder);
    ui_panel(12, 56, 376, 110);
    ui_text_fit(24, 62, 352, 0.4f, COL_DIM, b->cwd);
    if (sel >= 0) {
        const Entry *e = &b->entries[sel];
        ui_icon(file_icon(e), 44, 108, 40, ui_icon_color(file_icon(e)));
        ui_text_fit(74, 88, 304, 0.55f, COL_TEXT, e->name);
        if (e->dir) {
            ui_text(74, 114, 0.45f, COL_DIM, tr(STR_FOLDER));
        } else {
            ui_badge(74, 116, 60, tr(STR_SIZE));
            ui_format_size(entry_size(b, sel), size, sizeof(size));
            ui_text(142, 115, 0.45f, COL_TEXT, size);
        }
    }
    int marked = 0;
    for (int i = 0; i < b->count; i++) marked += b->entries[i].marked;
    if (marked) {
        snprintf(line, sizeof(line), "%d %s", marked, tr(STR_MARKED));
        ui_text(24, 172, 0.45f, COL_ORANGE, line);
    }
    if (clipCount) {
        snprintf(line, sizeof(line), "%d %s", clipCount, tr(STR_CLIPBOARD));
        ui_text(24, 190, 0.45f, COL_GREEN, line);
    }
    ui_format_size(fs_free_space(), size, sizeof(size));
    snprintf(line, sizeof(line), "%s: %s", tr(STR_FREE), size);
    ui_text_right(376, 190, 0.45f, COL_DIM, line);
}

/* ---- viewers ---- */

typedef struct {
    char **lines;
    int count;
} Lines;

static void view_lines(const char *title, const Lines *text)
{
    int first = 0;
    while (!g_quit) {
        ui_begin();
        ui_top_plain();
        for (int i = 0; i < 16 && first + i < text->count; i++)
            ui_text_fit(4, 4 + i * 14.5f, 392, 0.42f, COL_TEXT, text->lines[first + i]);
        ui_bottom();
        char position[64];
        snprintf(position, sizeof(position), "%d/%d", text->count ? first + 1 : 0, text->count);
        ui_panel(10, 20, 300, 110);
        ui_text_fit(22, 34, 276, 0.55f, COL_TEXT, title);
        ui_text(22, 60, 0.45f, COL_DIM, position);
        ui_text_fit(22, 100, 276, 0.45f, COL_DIM, tr(STR_HINT_SCROLL));
        ui_tabs(tr(STR_BACK), NULL);
        ui_end();
        hidScanInput();
        u32 repeat = hidKeysDownRepeat(), down = hidKeysDown();
        if ((down & KEY_B) || ui_tab_touched(down) == 1) return;
        if (repeat & KEY_DOWN) first++;
        if (repeat & KEY_UP) first--;
        if (repeat & KEY_RIGHT) first += 16;
        if (repeat & KEY_LEFT) first -= 16;
        if (first > text->count - 16) first = text->count - 16;
        if (first < 0) first = 0;
    }
}

static void view_file(const char *path, const char *name, bool hex)
{
    FILE *f = fopen(path, "rb");
    unsigned char *data = malloc(TEXT_LIMIT + 1);
    char **lines = calloc(MAX_LINES, sizeof(char *));
    Lines text = { lines, 0 };
    if (f && data && lines) {
        size_t n = fread(data, 1, hex ? MAX_LINES * 16 : TEXT_LIMIT, f);
        data[n] = 0;
        if (hex) {
            for (size_t at = 0; at < n && text.count < MAX_LINES; at += 16) {
                char line[96];
                int used = snprintf(line, sizeof(line), "%06X ", (unsigned)at);
                for (size_t i = at; i < at + 16; i++)
                    used += snprintf(line + used, sizeof(line) - used,
                                     i < n ? " %02X" : "   ", i < n ? data[i] : 0);
                if (!(lines[text.count] = strdup(line))) break;
                text.count++;
            }
        } else {
            for (size_t i = 0; i < n; i++)
                if (!data[i] || data[i] == '\r' || data[i] == '\t') data[i] = ' ';
            char *p = (char *)data;
            while (*p && text.count < MAX_LINES) {
                size_t length = strcspn(p, "\n");
                size_t take = length > 70 ? 70 : length;
                /* do not split a UTF-8 character */
                if (take < length)
                    while (take > 1 && ((unsigned char)p[take] & 0xC0) == 0x80) take--;
                if (!(lines[text.count] = strndup(p, take))) break;
                text.count++;
                p += take;
                if (*p == '\n') p++;
            }
        }
        view_lines(name, &text);
    }
    if (f) fclose(f);
    for (int i = 0; i < text.count; i++) free(lines[i]);
    free(lines);
    free(data);
}

static bool is_picture(const char *name)
{
    return has_extension(name, ".png") || has_extension(name, ".jpg") || has_extension(name, ".jpeg") ||
           has_extension(name, ".bmp");
}

static void view_picture(const char *path, const char *name)
{
    ui_status(tr(STR_LOADING), name);
    C3D_Tex tex;
    Tex3DS_SubTexture sub;
    int width = 0, height = 0;
    if (!images_file(path, &tex, &sub, &width, &height)) {
        ui_error(tr(STR_NO_IMAGE));
        return;
    }
    C2D_Image image = { &tex, &sub };
    char size[32];
    snprintf(size, sizeof(size), "%d x %d", width, height);
    while (!g_quit) {
        ui_begin();
        ui_top_plain();
        ui_image(image, 0, 0, 400, 240);
        ui_bottom();
        ui_panel(10, 20, 300, 90);
        ui_text_fit(22, 34, 276, 0.55f, COL_TEXT, name);
        ui_text(22, 66, 0.45f, COL_DIM, size);
        ui_tabs(tr(STR_BACK), NULL);
        ui_end();
        hidScanInput();
        u32 down = hidKeysDown();
        if ((down & (KEY_B | KEY_A)) || ui_tab_touched(down) == 1) break;
    }
    /* frames without it, so the GPU is done with the texture */
    ui_status(tr(STR_LOADING), "");
    ui_status(tr(STR_LOADING), "");
    C3D_TexDelete(&tex);
}

/* ---- actions ---- */

static bool zip_tick(void *ctx, const char *name, uint64_t done, uint64_t total)
{
    (void)ctx;
    return ui_progress(tr(STR_EXTRACTING), name, done, total);
}

static void extract(Browser *b, const char *path, const char *name)
{
    char folder[256], dest[PATH_LEN], error[128];
    snprintf(folder, sizeof(folder), "%s", name);
    char *dot = strrchr(folder, '.');
    if (dot && dot != folder) *dot = 0;
    if (!fs_unique(b->cwd, folder, dest, sizeof(dest))) return;
    ui_progress_begin();
    if (!zip_extract(path, dest, zip_tick, NULL, error, sizeof(error))) ui_error(error);
}

static void clip_clear(void)
{
    for (int i = 0; i < clipCount; i++) free(clip[i]);
    clipCount = 0;
}

/* The marked entries, or the selected one when nothing is marked. */
static int targets(const Browser *b, int sel, int *out)
{
    int n = 0;
    for (int i = 0; i < b->count; i++)
        if (b->entries[i].marked) out[n++] = i;
    if (!n && sel >= 0 && sel < b->count) out[n++] = sel;
    return n;
}

static void paste(Browser *b)
{
    for (int i = 0; i < clipCount; i++) {
        const char *from = clip[i];
        const char *name = strrchr(from, '/');
        name = name ? name + 1 : from;
        size_t n = strlen(from);
        if (!strncasecmp(b->cwd, from, n) && (b->cwd[n] == '/' || !b->cwd[n])) {
            ui_error(tr(STR_INTO_ITSELF));
            break;
        }
        char to[PATH_LEN];
        fs_join(to, sizeof(to), b->cwd, name);
        if (clipCut && !strcasecmp(to, from)) continue; /* already here */
        if (!fs_unique(b->cwd, name, to, sizeof(to))) break;
        bool ok = clipCut ? rename(from, to) == 0 : fs_copy_tree(from, to);
        if (!ok) {
            ui_error(from);
            break;
        }
    }
    if (clipCut) clip_clear();
}

static bool valid_name(const char *name)
{
    return name[0] && strcmp(name, ".") && strcmp(name, "..") && !strpbrk(name, "<>:\"/\\|?*");
}

static bool ask_name(const char *hint, const char *initial, char *out, size_t size)
{
    if (!ui_keyboard(hint, initial, out, size)) return false;
    if (valid_name(out)) return true;
    ui_error(tr(STR_BAD_NAME));
    return false;
}

static void install_path(const char *path)
{
    if (install_cia(path, NULL)) {
        if (g_config.deleteCia) remove(path);
        ui_message(tr(STR_INSTALL), tr(STR_DONE));
    }
}

static void install_all(Browser *b)
{
    if (!ui_confirm(tr(STR_INSTALL_ALL), b->cwd)) return;
    for (int i = 0; i < b->count && !g_quit; i++) {
        if (b->entries[i].dir || !has_extension(b->entries[i].name, ".cia")) continue;
        char path[PATH_LEN];
        fs_join(path, sizeof(path), b->cwd, b->entries[i].name);
        if (install_cia(path, NULL) && g_config.deleteCia) remove(path);
    }
    ui_message(tr(STR_INSTALL_ALL), tr(STR_DONE));
}

static void actions(Browser *b, int sel)
{
    static const StringId names[] = {
        STR_INSTALL, STR_EXTRACT, STR_COPY, STR_MOVE, STR_PASTE, STR_RENAME, STR_DELETE,
        STR_NEW_FOLDER, STR_VIEW_TEXT, STR_VIEW_HEX, STR_INSTALL_ALL, STR_VIEW_IMAGE
    };
    enum { A_INSTALL, A_EXTRACT, A_COPY, A_MOVE, A_PASTE, A_RENAME, A_DELETE,
           A_NEWDIR, A_TEXT, A_HEX, A_ALL, A_IMAGE };
    int ids[12], count = 0;
    const char *labels[12];
    const Entry *e = sel >= 0 && sel < b->count ? &b->entries[sel] : NULL;
    bool anyCia = false;
    for (int i = 0; i < b->count; i++)
        if (!b->entries[i].dir && has_extension(b->entries[i].name, ".cia")) anyCia = true;

    if (e && !e->dir && has_extension(e->name, ".cia")) ids[count++] = A_INSTALL;
    if (e && !e->dir && has_extension(e->name, ".zip")) ids[count++] = A_EXTRACT;
    if (e && !e->dir && is_picture(e->name)) ids[count++] = A_IMAGE;
    if (e) { ids[count++] = A_COPY; ids[count++] = A_MOVE; }
    if (clipCount) ids[count++] = A_PASTE;
    if (e) { ids[count++] = A_RENAME; ids[count++] = A_DELETE; }
    ids[count++] = A_NEWDIR;
    if (e && !e->dir) { ids[count++] = A_TEXT; ids[count++] = A_HEX; }
    if (anyCia) ids[count++] = A_ALL;
    for (int i = 0; i < count; i++) labels[i] = tr(names[ids[i]]);

    int choice = ui_menu(e ? e->name : b->cwd, labels, count);
    if (choice < 0) return;

    char path[PATH_LEN] = "";
    if (e) fs_join(path, sizeof(path), b->cwd, e->name);
    static int list[MAX_ENTRIES];
    int n = targets(b, sel, list);

    switch (ids[choice]) {
    case A_INSTALL:
        install_path(path);
        break;
    case A_EXTRACT:
        extract(b, path, e->name);
        break;
    case A_COPY:
    case A_MOVE:
        clip_clear();
        clipCut = ids[choice] == A_MOVE;
        for (int i = 0; i < n && clipCount < MAX_CLIP; i++) {
            char full[PATH_LEN];
            fs_join(full, sizeof(full), b->cwd, b->entries[list[i]].name);
            if ((clip[clipCount] = strdup(full))) clipCount++;
        }
        for (int i = 0; i < b->count; i++) b->entries[i].marked = false;
        return; /* keep the listing as it is */
    case A_PASTE:
        paste(b);
        break;
    case A_RENAME: {
        char name[256], to[PATH_LEN];
        if (!ask_name(tr(STR_RENAME), e->name, name, sizeof(name))) return;
        fs_join(to, sizeof(to), b->cwd, name);
        if (strcasecmp(name, e->name) && fs_exists(to)) ui_error(tr(STR_EXISTS));
        else if (rename(path, to)) ui_error(name);
        break;
    }
    case A_DELETE: {
        char text[400];
        if (n == 1) snprintf(text, sizeof(text), "%s\n%s", tr(STR_DELETE_Q), b->entries[list[0]].name);
        else snprintf(text, sizeof(text), "%s\n%d %s", tr(STR_DELETE_Q), n, tr(STR_MARKED));
        if (!ui_confirm(tr(STR_DELETE), text)) return;
        for (int i = 0; i < n; i++) {
            char full[PATH_LEN];
            fs_join(full, sizeof(full), b->cwd, b->entries[list[i]].name);
            if (!fs_remove_tree(full)) {
                ui_error(full);
                break;
            }
        }
        break;
    }
    case A_NEWDIR: {
        char name[256], to[PATH_LEN];
        if (!ask_name(tr(STR_NEW_FOLDER), NULL, name, sizeof(name))) return;
        fs_join(to, sizeof(to), b->cwd, name);
        if (fs_exists(to)) ui_error(tr(STR_EXISTS));
        else if (mkdir(to, 0777)) ui_error(name);
        break;
    }
    case A_IMAGE:
        view_picture(path, e->name);
        return;
    case A_TEXT:
    case A_HEX:
        view_file(path, e->name, ids[choice] == A_HEX);
        return;
    case A_ALL:
        install_all(b);
        break;
    }
    reload(b);
}

static void go_up(Browser *b, int *sel)
{
    char *slash = strrchr(b->cwd, '/');
    if (!slash) return;
    char child[256];
    snprintf(child, sizeof(child), "%s", slash + 1);
    if (slash == strchr(b->cwd, '/')) slash[1] = 0; /* keep "sdmc:/" */
    else *slash = 0;
    reload(b);
    *sel = 0;
    for (int i = 0; i < b->count; i++)
        if (!strcmp(b->entries[i].name, child)) *sel = i;
}

void screen_browser(const char *start)
{
    Browser b = { .count = 0 };
    b.entries = calloc(MAX_ENTRIES, sizeof(Entry));
    if (!b.entries) return;
    snprintf(b.cwd, sizeof(b.cwd), "%s", start);
    reload(&b);
    int sel = 0, scroll = 0;
    while (!g_quit) {
        UiList list = { .title = b.cwd, .hint = tr(STR_HINT_FILES), .count = b.count, .sel = sel,
                        .scroll = scroll, .ctx = &b, .row = row, .icon = icon, .top = top,
                        .action = tr(STR_ACTIONS) };
        u32 key = ui_list_run(&list);
        sel = list.sel;
        scroll = list.scroll;
        if (key == 0 || key == KEY_START) break;
        if (key == KEY_B) {
            if (!strcmp(b.cwd, "sdmc:/")) break;
            go_up(&b, &sel);
        } else if (key == KEY_X && b.count) {
            b.entries[sel].marked = !b.entries[sel].marked;
            if (sel + 1 < b.count) sel++;
        } else if (key == KEY_Y) {
            actions(&b, b.count ? sel : -1);
        } else if (key == KEY_SELECT) {
            reload(&b);
        } else if (key == KEY_A && b.count) {
            if (b.entries[sel].dir) {
                char next[PATH_LEN];
                fs_join(next, sizeof(next), b.cwd, b.entries[sel].name);
                snprintf(b.cwd, sizeof(b.cwd), "%s", next);
                reload(&b);
                sel = scroll = 0;
            } else {
                actions(&b, sel);
            }
        }
    }
    clear_entries(&b);
    free(b.entries);
}

static void manager_top(void *ctx, int sel)
{
    (void)ctx;
    static const Icon icons[] = { ICON_SD, ICON_QR, ICON_GLOBE, ICON_RECEIVE, ICON_TITLES, ICON_UPDATE };
    static const StringId names[] = { STR_SD_CARD, STR_SCAN_QR, STR_FROM_URL, STR_RECEIVE, STR_TITLES,
                                      STR_PHONE };
    char line[96], size[24];
    ui_title(ICON_FOLDER, tr(STR_FILE_MANAGER));
    ui_panel(20, 62, 360, 140);
    ui_icon(icons[sel], 200, 104, 52, ui_icon_color(icons[sel]));
    ui_text_center(200, 140, 0.62f, COL_TEXT, tr(names[sel]));
    ui_format_size(fs_free_space(), size, sizeof(size));
    snprintf(line, sizeof(line), "%s: %s", tr(STR_FREE), size);
    ui_text_center(200, 174, 0.45f, COL_DIM, line);
}

void screen_file_manager(void)
{
    int sel = 0;
    while (!g_quit) {
        UiGrid grid = { .choices = { { tr(STR_SD_CARD), ICON_SD }, { "QR", ICON_QR }, { "URL", ICON_GLOBE },
                                     { "PC", ICON_RECEIVE }, { tr(STR_TITLES), ICON_TITLES },
                                     { tr(STR_PHONE_SHORT), ICON_UPDATE } },
                        .count = 6, .sel = sel, .top = manager_top };
        if (i18n_get()) grid.choices[4].label = "Titles";
        int choice = ui_grid(&grid);
        if (choice < 0) return;
        sel = choice;
        switch (choice) {
        case 0: screen_browser("sdmc:/"); break;
        case 1: screen_qr(); break;
        case 2: {
            char url[URL_LEN];
            if (ui_keyboard(tr(STR_ENTER_URL), "https://", url, sizeof(url)))
                fetch_and_handle(url, true);
            break;
        }
        case 3: screen_receive(); break;
        case 4: screen_titles(); break;
        case 5: screen_phone(); break;
        }
    }
}
