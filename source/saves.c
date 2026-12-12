/* Save data lives in an archive of its own that only changes for good when it
   is committed. Restoring writes everything and commits at the very end, so
   anything that goes wrong before that leaves the save as it was. */
#include "saves.h"
#include "fsutil.h"
#include "i18n.h"
#include "net.h"
#include "ui.h"

#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SAVES_DIR APP_DIR "/saves"
#define MOUNT "save"
#define MAX_DEPTH 16
#define CHUNK (64 * 1024)
#define MAX_BACKUPS 64

static bool mount(u64 titleId)
{
    u32 path[3] = { MEDIATYPE_SD, (u32)titleId, (u32)(titleId >> 32) };
    FS_Path binary = { PATH_BINARY, sizeof(path), path };
    return R_SUCCEEDED(archiveMount(ARCHIVE_USER_SAVEDATA, binary, MOUNT));
}

/* No progress bar with a cancel button: stopping half way helps nobody. */
static void working(const char *path)
{
    static u64 last;
    u64 now = osGetTime();
    if (now - last < 150) return;
    last = now;
    const char *name = strrchr(path, '/');
    ui_status(tr(STR_COPYING), name && name[1] ? name + 1 : path);
}

static bool copy_file(const char *from, const char *to)
{
    FILE *in = fopen(from, "rb");
    FILE *out = in ? fopen(to, "wb") : NULL;
    u8 *buffer = malloc(CHUNK);
    bool ok = in && out && buffer;
    while (ok) {
        size_t n = fread(buffer, 1, CHUNK, in);
        if (!n) {
            ok = !ferror(in);
            break;
        }
        ok = fwrite(buffer, 1, n, out) == n;
        working(from);
    }
    if (in) fclose(in);
    if (out && fclose(out)) ok = false;
    free(buffer);
    return ok;
}

/* Copies what is inside from into to. No cancelling half way. */
static bool copy_inside(const char *from, const char *to, int depth, int *files)
{
    if (depth > MAX_DEPTH) return false;
    DIR *dir = opendir(from);
    char *a = malloc(PATH_LEN), *b = malloc(PATH_LEN);
    bool ok = dir && a && b;
    struct dirent *entry;
    while (ok && (entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        fs_join(a, PATH_LEN, from, entry->d_name);
        fs_join(b, PATH_LEN, to, entry->d_name);
        if (fs_is_dir(a)) {
            ok = (!mkdir(b, 0777) || fs_is_dir(b)) && copy_inside(a, b, depth + 1, files);
        } else {
            ok = copy_file(a, b);
            if (ok && files) (*files)++;
        }
    }
    if (dir) closedir(dir);
    free(a);
    free(b);
    return ok;
}

static bool empty_inside(const char *path, int depth)
{
    if (depth > MAX_DEPTH) return false;
    char *child = malloc(PATH_LEN);
    bool ok = child != NULL;
    /* reopen after each removal: deleting while listing skips entries */
    while (ok) {
        DIR *dir = opendir(path);
        if (!dir) { ok = false; break; }
        struct dirent *entry;
        do {
            entry = readdir(dir);
        } while (entry && (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")));
        if (!entry) { closedir(dir); break; }
        fs_join(child, PATH_LEN, path, entry->d_name);
        closedir(dir);
        ok = fs_is_dir(child) ? empty_inside(child, depth + 1) && !rmdir(child) : !unlink(child);
        working(child);
    }
    free(child);
    return ok;
}

static void folder_of(u64 titleId, char *out, size_t size)
{
    snprintf(out, size, SAVES_DIR "/%016llX", (unsigned long long)titleId);
}

/* Copies the mounted save to a new folder. It gets its final name only when it
   is complete, so a half copy can never be restored. 1 done, 0 nothing to copy,
   -1 failed. */
static int snapshot(u64 titleId, const char *suffix, char *out, size_t size)
{
    char folder[PATH_LEN], temp[PATH_LEN], stamp[32];
    folder_of(titleId, folder, sizeof(folder));
    mkdir(SAVES_DIR, 0777);
    mkdir(folder, 0777);
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    if (t) strftime(stamp, sizeof(stamp), "%Y-%m-%d %H.%M.%S", t);
    else snprintf(stamp, sizeof(stamp), "%llu", (unsigned long long)osGetTime());

    char name[96];
    snprintf(name, sizeof(name), "%s%s%s", stamp, suffix ? " " : "", suffix ? suffix : "");
    if (!fs_unique(folder, name, out, size)) return -1;
    fs_join(temp, sizeof(temp), folder, "incomplete.tmp");
    if (fs_exists(temp)) fs_remove_tree(temp);
    if (mkdir(temp, 0777)) return -1;

    int files = 0;
    bool ok = copy_inside(MOUNT ":/", temp, 0, &files);
    if (ok && files && !rename(temp, out)) return 1;
    fs_remove_tree(temp);
    return ok && !files ? 0 : -1;
}

void save_backup(u64 titleId, const char *name)
{
    if (!mount(titleId)) {
        ui_message(name, tr(STR_NO_SAVE));
        return;
    }
    net_keep_awake(true);
    char path[PATH_LEN];
    int result = snapshot(titleId, NULL, path, sizeof(path));
    archiveUnmount(MOUNT);
    net_keep_awake(false);
    if (result > 0) {
        /* the path has no spaces to wrap at, so it goes in pieces */
        char text[PATH_LEN + 64];
        const char *stamp = strrchr(path, '/');
        snprintf(text, sizeof(text), "%s\nSD:/3ds/IkersHub/saves/\n%016llX/\n%s", tr(STR_BACKUP_DONE),
                 (unsigned long long)titleId, stamp ? stamp + 1 : path);
        ui_message(name, text);
    } else if (!result) {
        ui_message(name, tr(STR_NO_SAVE));
    } else {
        ui_error(tr(STR_NO_SPACE));
    }
}

int save_keep(u64 titleId, const char *suffix)
{
    if (!mount(titleId)) return 0;
    char path[PATH_LEN];
    int result = snapshot(titleId, suffix, path, sizeof(path));
    archiveUnmount(MOUNT);
    return result;
}

typedef struct {
    char names[MAX_BACKUPS][64];
    int count;
} Backups;

static int newest_first(const void *a, const void *b)
{
    return strcmp((const char *)b, (const char *)a);
}

static void list_backups(u64 titleId, Backups *list)
{
    char folder[PATH_LEN];
    folder_of(titleId, folder, sizeof(folder));
    list->count = 0;
    DIR *dir = opendir(folder);
    struct dirent *entry;
    while (dir && (entry = readdir(dir))) {
        if (entry->d_name[0] == '.' || !strcmp(entry->d_name, "incomplete.tmp")) continue;
        if (strlen(entry->d_name) >= sizeof(list->names[0])) continue;
        /* when full, the oldest one makes room */
        int at = list->count;
        if (at == MAX_BACKUPS) {
            qsort(list->names, list->count, sizeof(list->names[0]), newest_first);
            at = MAX_BACKUPS - 1;
            if (strcmp(entry->d_name, list->names[at]) <= 0) continue;
        } else {
            list->count++;
        }
        strcpy(list->names[at], entry->d_name);
    }
    if (dir) closedir(dir);
    qsort(list->names, list->count, sizeof(list->names[0]), newest_first);
}

/* The chosen backup's folder. false if none. */
static bool choose(u64 titleId, const char *name, char *out, size_t size)
{
    static Backups list;
    static const char *options[MAX_BACKUPS];
    list_backups(titleId, &list);
    if (!list.count) {
        ui_message(name, tr(STR_NO_BACKUPS));
        return false;
    }
    for (int i = 0; i < list.count; i++) options[i] = list.names[i];
    int choice = ui_menu(name, options, list.count);
    if (choice < 0) return false;
    char folder[PATH_LEN];
    folder_of(titleId, folder, sizeof(folder));
    fs_join(out, size, folder, list.names[choice]);
    return true;
}

static int count_files(const char *path, int depth)
{
    DIR *dir = depth <= MAX_DEPTH ? opendir(path) : NULL;
    char *child = malloc(PATH_LEN);
    int files = 0;
    struct dirent *entry;
    while (dir && child && (entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        fs_join(child, PATH_LEN, path, entry->d_name);
        files += fs_is_dir(child) ? count_files(child, depth + 1) : 1;
    }
    if (dir) closedir(dir);
    free(child);
    return files;
}

/* Games with anti save-restore keep a number in the console; without removing
   it they would call the restored save corrupt. */
static void forget_secure_value(u64 titleId)
{
    u64 value = ((u64)SECUREVALUE_SLOT_SD << 32) | (u32)((u32)titleId & 0xFFFFFF00);
    u8 existed = 0;
    FSUSER_ControlSecureSave(SECURESAVE_ACTION_DELETE, &value, sizeof(value), &existed, sizeof(existed));
}

void save_restore(u64 titleId, const char *name)
{
    char from[PATH_LEN], kept[PATH_LEN];
    if (!choose(titleId, name, from, sizeof(from))) return;
    if (!count_files(from, 0)) {
        ui_error(tr(STR_SAVE_FAILED));
        return;
    }
    if (!ui_confirm(name, tr(STR_RESTORE_Q))) return;
    if (!mount(titleId)) {
        ui_message(name, tr(STR_NO_SAVE));
        return;
    }
    net_keep_awake(true);
    aptSetHomeAllowed(false);
    /* without a copy of what is there now, nothing is touched */
    bool ok = snapshot(titleId, tr(STR_BEFORE_RESTORE), kept, sizeof(kept)) >= 0;
    if (ok) {
        ok = empty_inside(MOUNT ":/", 0) && copy_inside(from, MOUNT ":/", 0, NULL) &&
             R_SUCCEEDED(archiveCommitSaveData(MOUNT));
    }
    /* unmounting without a commit throws the half done work away */
    archiveUnmount(MOUNT);
    if (ok) forget_secure_value(titleId);
    aptSetHomeAllowed(true);
    net_keep_awake(false);
    if (ok) ui_message(name, tr(STR_RESTORE_DONE));
    else ui_error(tr(STR_SAVE_FAILED));
}

void save_delete_backup(u64 titleId, const char *name)
{
    char path[PATH_LEN];
    if (!choose(titleId, name, path, sizeof(path))) return;
    const char *stamp = strrchr(path, '/');
    if (ui_confirm(stamp ? stamp + 1 : path, tr(STR_DELETE_Q)) && !fs_remove_tree(path)) ui_error(tr(STR_NO_SPACE));
}
