#include "fsutil.h"
#include "i18n.h"
#include "ui.h"

#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define CHUNK (128 * 1024)
#define MAX_DEPTH 32

void fs_join(char *out, size_t size, const char *dir, const char *name)
{
    size_t n = strlen(dir);
    snprintf(out, size, "%s%s%s", dir, n && dir[n - 1] == '/' ? "" : "/", name);
}

bool fs_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

bool fs_is_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

bool fs_unique(const char *dir, const char *name, char *out, size_t size)
{
    fs_join(out, size, dir, name);
    if (!fs_exists(out)) return true;
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) dot = name + strlen(name);
    for (int i = 2; i < 1000; i++) {
        char candidate[512];
        snprintf(candidate, sizeof(candidate), "%.*s (%d)%s", (int)(dot - name), name, i, dot);
        fs_join(out, size, dir, candidate);
        if (!fs_exists(out)) return true;
    }
    return false;
}

bool fs_replace(const char *from, const char *to)
{
    char old[PATH_LEN];
    snprintf(old, sizeof(old), "%s.old", to);
    /* the running .3dsx is held open by RomFS; let go before replacing it */
    bool self = g_selfPath[0] && !strcasecmp(to, g_selfPath);
    if (self) romfsExit();
    bool had = fs_exists(to);
    if (had) remove(old);
    bool ok = !had || rename(to, old) == 0;
    if (ok && rename(from, to)) {
        ok = false;
        if (had) rename(old, to);
    }
    if (ok && had) remove(old);
    if (self) romfsInit();
    return ok;
}

static bool remove_depth(const char *path, int depth)
{
    if (!fs_is_dir(path)) return unlink(path) == 0;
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
        ok = remove_depth(child, depth + 1);
        if (ui_progress(tr(STR_DELETE), child, 0, 0)) ok = false;
    }
    free(child);
    return ok && rmdir(path) == 0;
}

bool fs_remove_tree(const char *path)
{
    ui_progress_begin();
    return remove_depth(path, 0);
}

static bool copy_file(const char *from, const char *to)
{
    FILE *in = fopen(from, "rb");
    FILE *out = in ? fopen(to, "wb") : NULL;
    u8 *buffer = malloc(CHUNK);
    bool ok = in && out && buffer;
    uint64_t total = 0, done = 0;
    struct stat st;
    if (stat(from, &st) == 0) total = (uint64_t)st.st_size;
    while (ok) {
        size_t n = fread(buffer, 1, CHUNK, in);
        if (!n) {
            ok = !ferror(in);
            break;
        }
        ok = fwrite(buffer, 1, n, out) == n;
        done += n;
        if (ok && ui_progress(tr(STR_COPYING), from, done, total)) ok = false;
    }
    if (in) fclose(in);
    if (out && fclose(out)) ok = false;
    if (out && !ok) remove(to);
    free(buffer);
    return ok;
}

static bool copy_depth(const char *from, const char *to, int depth)
{
    if (!fs_is_dir(from)) return copy_file(from, to);
    if (depth > MAX_DEPTH || (mkdir(to, 0777) && !fs_is_dir(to))) return false;
    DIR *dir = opendir(from);
    char *a = malloc(PATH_LEN), *b = malloc(PATH_LEN);
    bool ok = dir && a && b;
    struct dirent *entry;
    while (ok && (entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        fs_join(a, PATH_LEN, from, entry->d_name);
        fs_join(b, PATH_LEN, to, entry->d_name);
        ok = copy_depth(a, b, depth + 1);
    }
    if (dir) closedir(dir);
    free(a);
    free(b);
    return ok;
}

bool fs_copy_tree(const char *from, const char *to)
{
    ui_progress_begin();
    return copy_depth(from, to, 0);
}

uint64_t fs_free_space(void)
{
    struct statvfs info;
    if (statvfs("sdmc:/", &info)) return 0;
    return (uint64_t)info.f_bsize * info.f_bfree;
}
