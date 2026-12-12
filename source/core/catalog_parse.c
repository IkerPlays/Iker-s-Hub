#include "catalog_parse.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

#define MAX_ITEMS 1000

void utf8_copy(char *out, size_t size, const char *in)
{
    size_t n = strlen(in);
    if (n >= size) {
        n = size - 1;
        while (n && ((unsigned char)in[n] & 0xC0) == 0x80) n--;
    }
    memcpy(out, in, n);
    out[n] = 0;
}

static const char *text(const cJSON *object, const char *key)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(value) ? value->valuestring : "";
}

static uint32_t whole(const cJSON *object, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsNumber(v) && v->valuedouble > 0 && v->valuedouble < 4e9 ? (uint32_t)v->valuedouble : 0;
}

static char *copy(const char *in, size_t max)
{
    size_t n = strlen(in);
    if (!n) return NULL;
    if (n >= max) n = max - 1;
    char *out = malloc(n + 1);
    if (out) utf8_copy(out, n + 1, in);
    return out;
}

/* a picture link; a cut one would be useless */
static char *link_copy(const cJSON *value)
{
    if (!cJSON_IsString(value) || !url_is_http(value->valuestring) || strlen(value->valuestring) >= 1024)
        return NULL;
    return copy(value->valuestring, 1024);
}

static void set_download(Download *d, const char *url, const cJSON *size)
{
    if (!url_is_http(url) || strlen(url) >= sizeof(d->url)) return;
    strcpy(d->url, url);
    d->size = cJSON_IsNumber(size) && size->valuedouble > 0 ? (uint64_t)size->valuedouble : 0;
}

bool catalog_parse(const char *json, Catalog *out)
{
    out->items = NULL;
    out->count = 0;
    cJSON *root = cJSON_Parse(json);
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "items");
    if (!cJSON_IsArray(list)) {
        cJSON_Delete(root);
        return false;
    }
    int total = cJSON_GetArraySize(list);
    if (total > MAX_ITEMS) total = MAX_ITEMS;
    out->items = calloc(total ? total : 1, sizeof(Item));
    if (!out->items) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON *entry;
    cJSON_ArrayForEach(entry, list) {
        if (out->count >= total) break;
        Item *item = &out->items[out->count];
        utf8_copy(item->id, sizeof(item->id), text(entry, "id"));
        utf8_copy(item->name, sizeof(item->name), text(entry, "name"));
        if (!item->id[0] || !item->name[0]) continue;
        utf8_copy(item->author, sizeof(item->author), text(entry, "author"));
        utf8_copy(item->description, sizeof(item->description), text(entry, "description"));
        utf8_copy(item->version, sizeof(item->version), text(entry, "version"));
        item->type = !strcmp(text(entry, "type"), "app") ? 1 : 0;
        item->official = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(entry, "official"));
        const cJSON *download;
        cJSON_ArrayForEach(download, cJSON_GetObjectItemCaseSensitive(entry, "downloads")) {
            const char *format = text(download, "format");
            const cJSON *size = cJSON_GetObjectItemCaseSensitive(download, "size");
            if (!strcmp(format, "cia")) set_download(&item->cia, text(download, "url"), size);
            else if (!strcmp(format, "3dsx")) set_download(&item->dsx, text(download, "url"), size);
        }
        const cJSON *count = cJSON_GetObjectItemCaseSensitive(entry, "count");
        if (cJSON_IsNumber(count) && count->valuedouble > 0 && count->valuedouble < 4e9)
            item->count = (uint32_t)count->valuedouble;
        item->likes = whole(entry, "likes");
        item->dislikes = whole(entry, "dislikes");
        utf8_copy(item->updated, sizeof(item->updated), text(entry, "updated"));
        utf8_copy(item->slug, sizeof(item->slug), text(entry, "slug"));
        utf8_copy(item->category, sizeof(item->category), text(entry, "category"));
        item->hasRepo = text(entry, "repo")[0] != 0;
        item->featured = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(entry, "featured"));
        item->notes = copy(text(entry, "notes"), 2048);
        item->icon = link_copy(cJSON_GetObjectItemCaseSensitive(entry, "icon"));
        int shots = 0;
        const cJSON *shot;
        cJSON_ArrayForEach(shot, cJSON_GetObjectItemCaseSensitive(entry, "screenshots")) {
            if (shots < MAX_SHOTS && (item->shots[shots] = link_copy(shot))) shots++;
        }
        out->count++;
    }
    cJSON_Delete(root);
    return true;
}

void catalog_free(Catalog *catalog)
{
    for (int i = 0; i < catalog->count; i++) {
        Item *item = &catalog->items[i];
        free(item->icon);
        free(item->notes);
        for (int s = 0; s < MAX_SHOTS; s++) free(item->shots[s]);
    }
    free(catalog->items);
    catalog->items = NULL;
    catalog->count = 0;
}

int versions_parse(const char *json, Version *out, int max)
{
    cJSON *root = cJSON_Parse(json);
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "versions");
    if (!cJSON_IsArray(list)) {
        cJSON_Delete(root);
        return -1;
    }
    int count = 0;
    const cJSON *entry;
    cJSON_ArrayForEach(entry, list) {
        if (count >= max) break;
        Version *v = &out[count];
        memset(v, 0, sizeof(*v));
        utf8_copy(v->version, sizeof(v->version), text(entry, "version"));
        utf8_copy(v->date, sizeof(v->date), text(entry, "date"));
        const cJSON *download;
        cJSON_ArrayForEach(download, cJSON_GetObjectItemCaseSensitive(entry, "downloads")) {
            const char *format = text(download, "format");
            const cJSON *size = cJSON_GetObjectItemCaseSensitive(download, "size");
            if (!strcmp(format, "cia")) set_download(&v->cia, text(download, "url"), size);
            else if (!strcmp(format, "3dsx")) set_download(&v->dsx, text(download, "url"), size);
        }
        if (v->version[0] && (v->cia.url[0] || v->dsx.url[0])) count++;
    }
    cJSON_Delete(root);
    return count;
}

bool release_parse(const char *json, char *tag, size_t tagSize, Download *cia, Download *dsx)
{
    memset(cia, 0, sizeof(*cia));
    memset(dsx, 0, sizeof(*dsx));
    tag[0] = 0;
    cJSON *root = cJSON_Parse(json);
    const cJSON *release = root;
    if (cJSON_IsArray(root)) {
        const cJSON *entry;
        release = NULL;
        cJSON_ArrayForEach(entry, root) {
            if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(entry, "draft"))) continue;
            if (!release || version_compare(text(entry, "tag_name"), text(release, "tag_name")) > 0)
                release = entry;
        }
    }
    utf8_copy(tag, tagSize, text(release, "tag_name"));
    const cJSON *asset;
    cJSON_ArrayForEach(asset, cJSON_GetObjectItemCaseSensitive(release, "assets")) {
        const char *name = text(asset, "name");
        const char *url = text(asset, "browser_download_url");
        const cJSON *size = cJSON_GetObjectItemCaseSensitive(asset, "size");
        if (has_extension(name, ".cia")) set_download(cia, url, size);
        else if (has_extension(name, ".3dsx")) set_download(dsx, url, size);
    }
    cJSON_Delete(root);
    return tag[0] != 0;
}
