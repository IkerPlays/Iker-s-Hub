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
#define EXTRA_DIR APP_DIR "/extdata"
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

static void folder_of(const char *root, u64 titleId, char *out, size_t size)
{
    snprintf(out, size, "%s/%016llX", root, (unsigned long long)titleId);
}

/* Copies the mounted save to a new folder. It gets its final name only when it
   is complete, so a half copy can never be restored. 1 done, 0 nothing to copy,
   -1 failed. */
static int snapshot(u64 titleId, const char *suffix, char *out, size_t size)
{
    char folder[PATH_LEN], temp[PATH_LEN], stamp[32];
    folder_of(SAVES_DIR, titleId, folder, sizeof(folder));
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

static void list_backups(const char *root, u64 titleId, Backups *list)
{
    char folder[PATH_LEN];
    folder_of(root, titleId, folder, sizeof(folder));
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
static bool choose(const char *root, u64 titleId, const char *name, char *out, size_t size)
{
    static Backups list;
    static const char *options[MAX_BACKUPS];
    list_backups(root, titleId, &list);
    if (!list.count) {
        ui_message(name, tr(STR_NO_BACKUPS));
        return false;
    }
    for (int i = 0; i < list.count; i++) options[i] = list.names[i];
    int choice = ui_menu(name, options, list.count);
    if (choice < 0) return false;
    char folder[PATH_LEN];
    folder_of(root, titleId, folder, sizeof(folder));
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
    if (!choose(SAVES_DIR, titleId, name, from, sizeof(from))) return;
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

static void delete_from(const char *root, u64 titleId, const char *name);

void save_delete_backup(u64 titleId, const char *name)
{
    delete_from(SAVES_DIR, titleId, name);
}

static void delete_from(const char *root, u64 titleId, const char *name)
{
    char path[PATH_LEN];
    if (!choose(root, titleId, name, path, sizeof(path))) return;
    const char *stamp = strrchr(path, '/');
    if (ui_confirm(stamp ? stamp + 1 : path, tr(STR_DELETE_Q)) && !fs_remove_tree(path)) ui_error(tr(STR_NO_SPACE));
}

/* ---- extra data ---- */

#define EXTRA_PATH 0x106 /* UTF-16 units of a path inside the archive */
/* reading past what was ever written in a file fails with this */
#define PAST_DATA 0xD900458B

/* Most games use their own number; a few share another one. */
static u32 extdata_id(u64 titleId)
{
    u32 low = (u32)titleId;
    switch (low) {
    case 0x00055E00: return 0x055D; /* Pokemon Y */
    case 0x0011C400: return 0x11C5; /* Pokemon Omega Ruby */
    case 0x00175E00: return 0x1648; /* Pokemon Moon */
    case 0x001B5100: return 0x1B50; /* Pokemon Ultra Moon */
    case 0x00179600:
    case 0x00179800: return 0x1794; /* Fire Emblem Fates, America */
    case 0x00179700:
    case 0x0017A800: return 0x1795; /* Fire Emblem Fates, Europe */
    case 0x0012DD00:
    case 0x0012DE00: return 0x12DC; /* Fire Emblem if */
    default: return low >> 8;
    }
}

static bool extra_open(u64 titleId, FS_Archive *archive)
{
    u32 path[3] = { MEDIATYPE_SD, extdata_id(titleId), 0 };
    FS_Path binary = { PATH_BINARY, sizeof(path), path };
    return R_SUCCEEDED(FSUSER_OpenArchive(archive, ARCHIVE_EXTDATA, binary));
}

static bool wide(const char *path, u16 *out)
{
    ssize_t n = utf8_to_utf16(out, (const u8 *)path, EXTRA_PATH - 1);
    if (n < 0 || n >= EXTRA_PATH - 1) return false;
    out[n] = 0;
    return true;
}

static bool extra_read(FS_Archive archive, const char *path, const char *to, u8 *buffer)
{
    u16 name[EXTRA_PATH];
    Handle file;
    u64 size = 0;
    if (!wide(path, name)) return false;
    if (R_FAILED(FSUSER_OpenFile(&file, archive, fsMakePath(PATH_UTF16, name), FS_OPEN_READ, 0))) return false;
    FILE *out = R_SUCCEEDED(FSFILE_GetSize(file, &size)) ? fopen(to, "wb") : NULL;
    bool ok = out != NULL;
    u64 at = 0;
    u32 chunk = CHUNK;
    while (ok && at < size) {
        u32 want = size - at < chunk ? (u32)(size - at) : chunk, got = 0;
        Result result = FSFILE_Read(file, &got, at, buffer, want);
        if ((u32)result == PAST_DATA) {
            if (chunk > 1) { chunk /= 2; continue; }
            break; /* the rest was never written */
        }
        if (R_FAILED(result) || !got) ok = false;
        else {
            ok = fwrite(buffer, 1, got, out) == got;
            at += got;
            working(path);
        }
    }
    /* the copy keeps the size of the file, which restoring needs */
    memset(buffer, 0, CHUNK);
    while (ok && at < size) {
        u32 n = size - at < CHUNK ? (u32)(size - at) : CHUNK;
        ok = fwrite(buffer, 1, n, out) == n;
        at += n;
    }
    if (out && fclose(out)) ok = false;
    FSFILE_Close(file);
    return ok;
}

/* Copies a folder of the archive ("" is all of it) to the SD card. */
static bool extra_copy_out(FS_Archive archive, const char *inside, const char *to, int depth, int *files, u8 *buffer)
{
    u16 name[EXTRA_PATH];
    Handle dir;
    if (depth > MAX_DEPTH || !wide(inside[0] ? inside : "/", name)) return false;
    if (R_FAILED(FSUSER_OpenDirectory(&dir, archive, fsMakePath(PATH_UTF16, name)))) return false;
    FS_DirectoryEntry *entry = malloc(sizeof(*entry));
    char *a = malloc(PATH_LEN), *b = malloc(PATH_LEN);
    bool ok = entry && a && b;
    while (ok) {
        u32 count = 0;
        if (R_FAILED(FSDIR_Read(dir, &count, 1, entry))) ok = false;
        if (!ok || !count) break;
        char leaf[EXTRA_PATH * 3] = { 0 };
        ssize_t n = utf16_to_utf8((u8 *)leaf, entry->name, sizeof(leaf) - 1);
        /* a name that could point somewhere else is not copied */
        if (n <= 0 || strchr(leaf, '/') || !strcmp(leaf, ".") || !strcmp(leaf, "..")) { ok = false; break; }
        snprintf(a, PATH_LEN, "%s/%s", inside, leaf);
        fs_join(b, PATH_LEN, to, leaf);
        if (entry->attributes & FS_ATTRIBUTE_DIRECTORY) {
            ok = !mkdir(b, 0777) && extra_copy_out(archive, a, b, depth + 1, files, buffer);
        } else {
            ok = extra_read(archive, a, b, buffer);
            if (ok) (*files)++;
        }
    }
    FSDIR_Close(dir);
    free(entry);
    free(a);
    free(b);
    return ok;
}

/* A file of another size is made again: these cannot grow. */
static bool extra_write(FS_Archive archive, const char *from, const char *path, u8 *buffer)
{
    u16 name[EXTRA_PATH];
    if (!wide(path, name)) return false;
    FS_Path inside = fsMakePath(PATH_UTF16, name);
    FILE *in = fopen(from, "rb");
    if (!in || fseek(in, 0, SEEK_END)) {
        if (in) fclose(in);
        return false;
    }
    long size = ftell(in);
    rewind(in);
    Handle file = 0;
    u64 there = 0;
    bool open = R_SUCCEEDED(FSUSER_OpenFile(&file, archive, inside, FS_OPEN_WRITE, 0));
    if (open && (R_FAILED(FSFILE_GetSize(file, &there)) || there != (u64)size)) {
        FSFILE_Close(file);
        open = false;
        FSUSER_DeleteFile(archive, inside);
    }
    if (!open)
        open = size >= 0 && R_SUCCEEDED(FSUSER_CreateFile(archive, inside, 0, (u64)size)) &&
               R_SUCCEEDED(FSUSER_OpenFile(&file, archive, inside, FS_OPEN_WRITE, 0));
    bool ok = open;
    u64 at = 0;
    while (ok && at < (u64)size) {
        size_t n = fread(buffer, 1, CHUNK, in);
        u32 written = 0;
        ok = n && R_SUCCEEDED(FSFILE_Write(file, &written, at, buffer, (u32)n, FS_WRITE_FLUSH)) && written == n;
        at += n;
        working(from);
    }
    if (open) FSFILE_Close(file);
    fclose(in);
    return ok;
}

/* Writes a backup over the archive. Files the backup does not have are left. */
static bool extra_copy_in(FS_Archive archive, const char *from, const char *inside, int depth, u8 *buffer)
{
    if (depth > MAX_DEPTH) return false;
    DIR *dir = opendir(from);
    char *a = malloc(PATH_LEN), *b = malloc(PATH_LEN);
    bool ok = dir && a && b;
    struct dirent *entry;
    while (ok && (entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        fs_join(a, PATH_LEN, from, entry->d_name);
        snprintf(b, PATH_LEN, "%s/%s", inside, entry->d_name);
        if (fs_is_dir(a)) {
            u16 name[EXTRA_PATH];
            ok = wide(b, name);
            /* it fails when it is already there, which is fine: a folder that
               really is missing makes its files fail */
            if (ok) FSUSER_CreateDirectory(archive, fsMakePath(PATH_UTF16, name), 0);
            ok = ok && extra_copy_in(archive, a, b, depth + 1, buffer);
        } else {
            ok = extra_write(archive, a, b, buffer);
        }
    }
    if (dir) closedir(dir);
    free(a);
    free(b);
    return ok;
}

/* Like snapshot(), for extra data. */
static int extra_snapshot(FS_Archive archive, u64 titleId, const char *suffix, char *out, size_t size, u8 *buffer)
{
    char folder[PATH_LEN], temp[PATH_LEN], stamp[32];
    folder_of(EXTRA_DIR, titleId, folder, sizeof(folder));
    mkdir(EXTRA_DIR, 0777);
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
    bool ok = extra_copy_out(archive, "", temp, 0, &files, buffer);
    if (ok && files && !rename(temp, out)) return 1;
    fs_remove_tree(temp);
    return ok && !files ? 0 : -1;
}

void extdata_backup(u64 titleId, const char *name)
{
    FS_Archive archive;
    u8 *buffer = malloc(CHUNK);
    if (!buffer || !extra_open(titleId, &archive)) {
        ui_message(name, tr(STR_NO_EXTRA));
        free(buffer);
        return;
    }
    net_keep_awake(true);
    char path[PATH_LEN];
    int result = extra_snapshot(archive, titleId, NULL, path, sizeof(path), buffer);
    FSUSER_CloseArchive(archive);
    free(buffer);
    net_keep_awake(false);
    if (result > 0) {
        char text[PATH_LEN + 64];
        const char *stamp = strrchr(path, '/');
        snprintf(text, sizeof(text), "%s\nSD:/3ds/IkersHub/extdata/\n%016llX/\n%s", tr(STR_BACKUP_DONE),
                 (unsigned long long)titleId, stamp ? stamp + 1 : path);
        ui_message(name, text);
    } else if (!result) {
        ui_message(name, tr(STR_NO_EXTRA));
    } else {
        ui_error(tr(STR_EXTRA_COPY_FAILED));
    }
}

void extdata_restore(u64 titleId, const char *name)
{
    char from[PATH_LEN], kept[PATH_LEN] = "";
    if (!choose(EXTRA_DIR, titleId, name, from, sizeof(from))) return;
    if (!count_files(from, 0)) {
        ui_error(tr(STR_SAVE_FAILED));
        return;
    }
    if (!ui_confirm(name, tr(STR_EXTRA_RESTORE_Q))) return;
    FS_Archive archive;
    u8 *buffer = malloc(CHUNK);
    if (!buffer || !extra_open(titleId, &archive)) {
        ui_message(name, tr(STR_NO_EXTRA));
        free(buffer);
        return;
    }
    net_keep_awake(true);
    aptSetHomeAllowed(false);
    /* without a copy of what is there now, nothing is touched */
    int before = extra_snapshot(archive, titleId, tr(STR_BEFORE_RESTORE), kept, sizeof(kept), buffer);
    bool ok = before >= 0 && extra_copy_in(archive, from, "", 0, buffer);
    bool undone = before > 0 && !ok && extra_copy_in(archive, kept, "", 0, buffer);
    FSUSER_CloseArchive(archive);
    free(buffer);
    aptSetHomeAllowed(true);
    net_keep_awake(false);
    if (ok) ui_message(name, tr(STR_RESTORE_DONE));
    else if (before < 0) ui_error(tr(STR_SAVE_FAILED));
    else ui_error(tr(undone ? STR_EXTRA_UNDONE : STR_EXTRA_BROKEN));
}

void extdata_delete_backup(u64 titleId, const char *name)
{
    delete_from(EXTRA_DIR, titleId, name);
}
