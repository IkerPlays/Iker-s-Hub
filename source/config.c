#include "config.h"
#include "core/util.h"
#include "i18n.h"
#include "theme.h"

#include <strings.h>
#include <sys/stat.h>

#include "cJSON.h"

#define MAX_INSTALLED 512

Config g_config;
static Installed installed[MAX_INSTALLED];
static int installedCount;

char *read_file_text(const char *path, size_t max)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *text = NULL;
    if (!fseek(f, 0, SEEK_END)) {
        long size = ftell(f);
        if (size >= 0 && (size_t)size <= max && !fseek(f, 0, SEEK_SET) && (text = malloc(size + 1))) {
            size_t got = fread(text, 1, size, f);
            text[got] = 0;
        }
    }
    fclose(f);
    return text;
}

bool write_file_atomic(const char *path, const char *text)
{
    char temp[PATH_LEN];
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    FILE *f = fopen(temp, "wb");
    if (!f) return false;
    size_t n = strlen(text);
    bool ok = fwrite(text, 1, n, f) == n;
    if (fclose(f)) ok = false;
    if (ok) {
        remove(path);
        ok = rename(temp, path) == 0;
    }
    if (!ok) remove(temp);
    return ok;
}

static const char *json_text(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}

void config_load(void)
{
    u8 language = CFG_LANGUAGE_ES;
    if (R_SUCCEEDED(cfguInit())) {
        CFGU_GetSystemLanguage(&language);
        cfguExit();
    }
    g_config.lang = language == CFG_LANGUAGE_ES ? 0 : 1;
    g_config.checkOnStart = true;
    g_config.deleteCia = true;
    g_config.devbuilds = strstr(APP_VERSION, "-dev") != NULL;
    g_config.refresh = 5;
    g_config.theme = 0;
    snprintf(g_config.music, sizeof(g_config.music), "tune:0");
    g_config.musicVolume = 70;
    g_config.sounds = true;
    snprintf(g_config.server, sizeof(g_config.server), "%s", DEFAULT_SERVER);

    char *text = read_file_text(CONFIG_PATH, 16384);
    cJSON *root = text ? cJSON_Parse(text) : NULL;
    if (root) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, "lang");
        if (cJSON_IsNumber(v)) g_config.lang = v->valueint == 1;
        v = cJSON_GetObjectItemCaseSensitive(root, "checkOnStart");
        if (cJSON_IsBool(v)) g_config.checkOnStart = cJSON_IsTrue(v);
        v = cJSON_GetObjectItemCaseSensitive(root, "deleteCia");
        if (cJSON_IsBool(v)) g_config.deleteCia = cJSON_IsTrue(v);
        v = cJSON_GetObjectItemCaseSensitive(root, "devbuilds");
        if (cJSON_IsBool(v)) g_config.devbuilds = cJSON_IsTrue(v);
        v = cJSON_GetObjectItemCaseSensitive(root, "refresh");
        if (cJSON_IsNumber(v) && v->valueint >= 0 && v->valueint <= 3600) g_config.refresh = v->valueint;
        v = cJSON_GetObjectItemCaseSensitive(root, "theme");
        if (cJSON_IsNumber(v) && v->valueint >= 0 && v->valueint < THEME_COUNT) g_config.theme = v->valueint;
        const char *music = json_text(root, "music");
        if (music[0]) utf8_copy(g_config.music, sizeof(g_config.music), music);
        v = cJSON_GetObjectItemCaseSensitive(root, "musicVolume");
        if (cJSON_IsNumber(v) && v->valueint >= 0 && v->valueint <= 100) g_config.musicVolume = v->valueint;
        v = cJSON_GetObjectItemCaseSensitive(root, "sounds");
        if (cJSON_IsBool(v)) g_config.sounds = cJSON_IsTrue(v);
        const char *server = json_text(root, "server");
        if (url_is_http(server)) utf8_copy(g_config.server, sizeof(g_config.server), server);
    }
    cJSON_Delete(root);
    free(text);
    i18n_set(g_config.lang);
    theme_set(g_config.theme);
}

void config_save(void)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "lang", g_config.lang);
    cJSON_AddBoolToObject(root, "checkOnStart", g_config.checkOnStart);
    cJSON_AddNumberToObject(root, "theme", g_config.theme);
    cJSON_AddStringToObject(root, "music", g_config.music);
    cJSON_AddNumberToObject(root, "musicVolume", g_config.musicVolume);
    cJSON_AddBoolToObject(root, "sounds", g_config.sounds);
    cJSON_AddBoolToObject(root, "deleteCia", g_config.deleteCia);
    cJSON_AddBoolToObject(root, "devbuilds", g_config.devbuilds);
    cJSON_AddNumberToObject(root, "refresh", g_config.refresh);
    /* only a changed server is stored, so a new default reaches everyone else */
    if (strcmp(g_config.server, DEFAULT_SERVER))
        cJSON_AddStringToObject(root, "server", g_config.server);
    char *text = cJSON_Print(root);
    if (text) write_file_atomic(CONFIG_PATH, text);
    cJSON_free(text);
    cJSON_Delete(root);
}

static void installed_save(void)
{
    cJSON *list = cJSON_CreateArray();
    for (int i = 0; i < installedCount; i++) {
        const Installed *e = &installed[i];
        char title[24];
        snprintf(title, sizeof(title), "%016llx", (unsigned long long)e->titleId);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", e->id);
        cJSON_AddStringToObject(o, "name", e->name);
        cJSON_AddStringToObject(o, "version", e->version);
        cJSON_AddStringToObject(o, "format", e->format);
        cJSON_AddStringToObject(o, "titleId", title);
        cJSON_AddStringToObject(o, "path", e->path);
        if (e->skip[0]) cJSON_AddStringToObject(o, "skip", e->skip);
        cJSON_AddItemToArray(list, o);
    }
    char *text = cJSON_Print(list);
    if (text) write_file_atomic(INSTALLED_PATH, text);
    cJSON_free(text);
    cJSON_Delete(list);
}

void installed_load(void)
{
    installedCount = 0;
    char *text = read_file_text(INSTALLED_PATH, 512 * 1024);
    cJSON *list = text ? cJSON_Parse(text) : NULL;
    const cJSON *o;
    cJSON_ArrayForEach(o, list) {
        if (installedCount >= MAX_INSTALLED) break;
        Installed *e = &installed[installedCount];
        memset(e, 0, sizeof(*e));
        utf8_copy(e->id, sizeof(e->id), json_text(o, "id"));
        utf8_copy(e->name, sizeof(e->name), json_text(o, "name"));
        utf8_copy(e->version, sizeof(e->version), json_text(o, "version"));
        utf8_copy(e->format, sizeof(e->format), json_text(o, "format"));
        utf8_copy(e->path, sizeof(e->path), json_text(o, "path"));
        utf8_copy(e->skip, sizeof(e->skip), json_text(o, "skip"));
        e->titleId = strtoull(json_text(o, "titleId"), NULL, 16);
        if (e->id[0]) installedCount++;
    }
    cJSON_Delete(list);
    free(text);
}

Installed *installed_find(const char *id)
{
    for (int i = 0; i < installedCount; i++)
        if (!strcmp(installed[i].id, id)) return &installed[i];
    return NULL;
}

void installed_put(const Installed *entry)
{
    Installed *slot = installed_find(entry->id);
    if (!slot) {
        if (installedCount >= MAX_INSTALLED) return;
        slot = &installed[installedCount++];
    }
    *slot = *entry;
    installed_save();
}

static void remove_at(int i)
{
    installed[i] = installed[--installedCount];
}

void installed_remove(const char *id)
{
    Installed *e = installed_find(id);
    if (!e) return;
    remove_at((int)(e - installed));
    installed_save();
}

void installed_remove_title(uint64_t titleId)
{
    bool changed = false;
    for (int i = installedCount - 1; i >= 0; i--)
        if (installed[i].titleId == titleId) {
            remove_at(i);
            changed = true;
        }
    if (changed) installed_save();
}

bool installed_path_taken(const char *path, const char *id)
{
    for (int i = 0; i < installedCount; i++)
        if (strcmp(installed[i].id, id) && !strcasecmp(installed[i].path, path)) return true;
    return false;
}

#define MAX_FAVORITES 512

static char favorites[MAX_FAVORITES][48];
static int favoriteCount;

void favorites_load(void)
{
    favoriteCount = 0;
    char *text = read_file_text(FAVORITES_PATH, 64 * 1024);
    cJSON *list = text ? cJSON_Parse(text) : NULL;
    const cJSON *id;
    cJSON_ArrayForEach(id, list) {
        if (favoriteCount >= MAX_FAVORITES) break;
        if (cJSON_IsString(id) && id->valuestring[0])
            utf8_copy(favorites[favoriteCount++], sizeof(favorites[0]), id->valuestring);
    }
    cJSON_Delete(list);
    free(text);
}

static int favorite_at(const char *id)
{
    for (int i = 0; i < favoriteCount; i++)
        if (!strcmp(favorites[i], id)) return i;
    return -1;
}

bool favorite_is(const char *id) { return favorite_at(id) >= 0; }

void favorite_toggle(const char *id)
{
    int i = favorite_at(id);
    if (i >= 0) memcpy(favorites[i], favorites[--favoriteCount], sizeof(favorites[0]));
    else if (favoriteCount < MAX_FAVORITES) utf8_copy(favorites[favoriteCount++], sizeof(favorites[0]), id);
    cJSON *list = cJSON_CreateArray();
    for (int k = 0; k < favoriteCount; k++) cJSON_AddItemToArray(list, cJSON_CreateString(favorites[k]));
    char *text = cJSON_Print(list);
    if (text) write_file_atomic(FAVORITES_PATH, text);
    cJSON_free(text);
    cJSON_Delete(list);
}

bool installed_present(const Installed *entry)
{
    if (entry->titleId) {
        u64 id = entry->titleId;
        AM_TitleInfo info;
        FS_MediaType media = (id >> 32) & 0x8000 ? MEDIATYPE_NAND : MEDIATYPE_SD;
        return R_SUCCEEDED(AM_GetTitleInfo(media, 1, &id, &info));
    }
    struct stat st;
    return entry->path[0] && stat(entry->path, &st) == 0;
}
