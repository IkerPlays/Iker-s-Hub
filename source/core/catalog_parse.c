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
        out->count++;
    }
    cJSON_Delete(root);
    return true;
}

void catalog_free(Catalog *catalog)
{
    free(catalog->items);
    catalog->items = NULL;
    catalog->count = 0;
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
