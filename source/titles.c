/* Installed titles on the SD card: see, open and uninstall. */
#include "app.h"
#include "config.h"
#include "i18n.h"
#include "install.h"
#include "saves.h"
#include "ui.h"

#include <strings.h>

typedef struct {
    u64 id;
    u64 size;
    u16 version;
    char name[96];
    char publisher[96];
} Title;

typedef struct {
    Title *items;
    int count;
} Titles;

static void from_utf16(char *out, size_t size, const u16 *in, size_t units)
{
    u16 text[0x81] = { 0 };
    memcpy(text, in, (units > 0x80 ? 0x80 : units) * 2);
    ssize_t n = utf16_to_utf8((u8 *)out, text, size - 1);
    if (n < 0) n = 0;
    if ((size_t)n > size - 1) n = (ssize_t)size - 1;
    out[n] = 0;
    for (char *p = out; *p; p++)
        if (*p == '\n') *p = ' ';
}

/* Name and publisher come from the title's own icon data (SMDH). */
static void read_name(Title *title)
{
    u32 archivePath[4] = { (u32)title->id, (u32)(title->id >> 32), MEDIATYPE_SD, 0 };
    static const u32 filePath[5] = { 0, 0, 2, 0x6E6F6369, 0 };
    FS_Path archive = { PATH_BINARY, sizeof(archivePath), archivePath };
    FS_Path file = { PATH_BINARY, sizeof(filePath), filePath };
    Handle handle;
    if (R_FAILED(FSUSER_OpenFileDirectly(&handle, ARCHIVE_SAVEDATA_AND_CONTENT, archive, file,
                                         FS_OPEN_READ, 0)))
        return;
    u8 *smdh = malloc(0x36C0);
    u32 read = 0;
    if (smdh && R_SUCCEEDED(FSFILE_Read(handle, &read, 0, smdh, 0x36C0)) && read == 0x36C0 &&
        !memcmp(smdh, "SMDH", 4)) {
        int language = g_config.lang == 0 ? 5 : 1; /* Spanish or English */
        const u8 *entry = smdh + 8 + language * 0x200;
        if (!*(const u16 *)entry) entry = smdh + 8 + 1 * 0x200;
        from_utf16(title->name, sizeof(title->name), (const u16 *)entry, 0x40);
        from_utf16(title->publisher, sizeof(title->publisher), (const u16 *)(entry + 0x180), 0x40);
    }
    free(smdh);
    FSFILE_Close(handle);
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(((const Title *)a)->name, ((const Title *)b)->name);
}

static void load(Titles *t)
{
    free(t->items);
    t->items = NULL;
    t->count = 0;
    u32 count = 0, read = 0;
    if (R_FAILED(AM_GetTitleCount(MEDIATYPE_SD, &count)) || !count) return;
    u64 *ids = malloc(count * sizeof(u64));
    t->items = calloc(count, sizeof(Title));
    if (ids && t->items && R_SUCCEEDED(AM_GetTitleList(&read, MEDIATYPE_SD, count, ids))) {
        ui_progress_begin();
        for (u32 i = 0; i < read; i++) {
            /* applications and demos only; updates and DLC go with their game */
            u32 high = (u32)(ids[i] >> 32);
            if (high != 0x00040000 && high != 0x00040002) continue;
            Title *title = &t->items[t->count++];
            title->id = ids[i];
            snprintf(title->name, sizeof(title->name), "%016llX", (unsigned long long)ids[i]);
            AM_TitleInfo info;
            if (R_SUCCEEDED(AM_GetTitleInfo(MEDIATYPE_SD, 1, &ids[i], &info))) {
                title->size = info.size;
                title->version = info.version;
            }
            read_name(title);
            if (ui_progress(tr(STR_LOADING), title->name, 0, 0)) break;
        }
        qsort(t->items, t->count, sizeof(Title), by_name);
    }
    free(ids);
}

static void row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    (void)marked;
    const Title *title = &((Titles *)ctx)->items[i];
    snprintf(label, ln, "%s", title->name);
    ui_format_size(title->size, right, rn);
}

static void top(void *ctx, int sel)
{
    ui_title(ICON_TITLES, tr(STR_TITLES));
    if (sel < 0) return;
    const Title *title = &((Titles *)ctx)->items[sel];
    char line[96], size[24];
    ui_panel(12, 58, 376, 156);
    ui_text_fit(24, 68, 352, 0.62f, COL_TEXT, title->name);
    ui_text_fit(24, 92, 352, 0.45f, COL_DIM, title->publisher);
    ui_badge(24, 122, 70, "Title ID");
    snprintf(line, sizeof(line), "%016llX", (unsigned long long)title->id);
    ui_text(102, 121, 0.45f, COL_TEXT, line);
    ui_badge(24, 144, 70, tr(STR_SIZE));
    ui_format_size(title->size, size, sizeof(size));
    ui_text(102, 143, 0.45f, COL_TEXT, size);
    ui_badge(24, 166, 70, tr(STR_VERSION));
    snprintf(line, sizeof(line), "%u", title->version);
    ui_text(102, 165, 0.45f, COL_TEXT, line);
}

static Icon icon(void *ctx, int i)
{
    (void)ctx; (void)i;
    return ICON_CUBE;
}

void screen_titles(void)
{
    Titles titles = { 0 };
    load(&titles);
    int sel = 0;
    while (!g_quit) {
        UiList list = { .title = tr(STR_TITLES), .hint = tr(STR_HINT_MENU), .count = titles.count,
                        .sel = sel, .ctx = &titles, .row = row, .icon = icon, .top = top };
        u32 key = ui_list_run(&list);
        sel = list.sel;
        if (key == KEY_B || key == 0) break;
        if (key != KEY_A || !titles.count) continue;

        const Title *title = &titles.items[sel];
        const char *options[8];
        int ids[8], count = 0;
        if (!envIsHomebrew()) { ids[count] = 0; options[count++] = tr(STR_OPEN_APP); }
        ids[count] = 2; options[count++] = tr(STR_BACKUP_SAVE);
        ids[count] = 3; options[count++] = tr(STR_RESTORE_SAVE);
        ids[count] = 4; options[count++] = tr(STR_DELETE_BACKUP);
        ids[count] = 5; options[count++] = tr(STR_BACKUP_EXTRA);
        ids[count] = 6; options[count++] = tr(STR_RESTORE_EXTRA);
        ids[count] = 7; options[count++] = tr(STR_DELETE_EXTRA);
        if (!is_own_title(title->id)) { ids[count] = 1; options[count++] = tr(STR_UNINSTALL); }
        int choice = ui_menu(title->name, options, count);
        if (choice < 0) continue;
        if (ids[choice] == 2) {
            save_backup(title->id, title->name);
        } else if (ids[choice] == 3) {
            save_restore(title->id, title->name);
        } else if (ids[choice] == 4) {
            save_delete_backup(title->id, title->name);
        } else if (ids[choice] == 5) {
            extdata_backup(title->id, title->name);
        } else if (ids[choice] == 6) {
            extdata_restore(title->id, title->name);
        } else if (ids[choice] == 7) {
            extdata_delete_backup(title->id, title->name);
        } else if (ids[choice] == 0) {
            aptSetChainloader(title->id, MEDIATYPE_SD);
            g_quit = true;
        } else if (ui_confirm(title->name, tr(STR_DELETE_TITLE_Q))) {
            Result result = AM_DeleteTitle(MEDIATYPE_SD, title->id);
            if (R_FAILED(result)) {
                char text[64];
                snprintf(text, sizeof(text), "0x%08lX", (unsigned long)result);
                ui_error(text);
            } else {
                AM_DeleteTicket(title->id);
                installed_remove_title(title->id);
                load(&titles);
            }
        }
    }
    free(titles.items);
}
