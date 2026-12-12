#include "util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int compare_numbers(const char *a, const char *b)
{
    while (*a && !isdigit((unsigned char)*a)) a++;
    while (*b && !isdigit((unsigned char)*b)) b++;
    while (*a || *b) {
        unsigned long x = strtoul(a, (char **)&a, 10);
        unsigned long y = strtoul(b, (char **)&b, 10);
        if (x != y) return x < y ? -1 : 1;
        if (*a == '.') a++;
        else a = "";
        if (*b == '.') b++;
        else b = "";
    }
    return 0;
}

/* "1.2.0" is newer than "1.2.0-dev.3", which is newer than "1.2.0-dev.2". */
int version_compare(const char *a, const char *b)
{
    char base[2][64];
    unsigned long dev[2];
    const char *in[2] = { a, b };
    for (int i = 0; i < 2; i++) {
        const char *suffix = strstr(in[i], "-dev");
        size_t n = suffix ? (size_t)(suffix - in[i]) : strlen(in[i]);
        snprintf(base[i], sizeof(base[i]), "%.*s", (int)n, in[i]);
        dev[i] = suffix ? strtoul(suffix + 4 + (suffix[4] == '.'), NULL, 10) : ~0UL;
    }
    int result = compare_numbers(base[0], base[1]);
    if (result) return result;
    return dev[0] < dev[1] ? -1 : dev[0] > dev[1];
}

bool url_is_http(const char *url)
{
    return (!strncasecmp(url, "http://", 7) && url[7]) ||
           (!strncasecmp(url, "https://", 8) && url[8]);
}

void sanitize_filename(char *name)
{
    for (char *p = name; *p; p++)
        if ((unsigned char)*p < 32 || strchr("<>:\"/\\|?*", *p)) *p = '_';
    size_t len = strlen(name);
    while (len && (name[len - 1] == '.' || name[len - 1] == ' ')) name[--len] = 0;
}

static int hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c |= 32;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

void url_filename(const char *url, char *out, size_t size)
{
    const char *start = strstr(url, "://");
    start = start ? start + 3 : url;
    size_t end = strcspn(start, "?#");
    size_t begin = end;
    while (begin && start[begin - 1] != '/') begin--;
    size_t n = 0;
    if (begin) { /* begin == 0 means the URL is only a host name */
        for (size_t i = begin; i < end && n + 1 < size; i++) {
            char c = start[i];
            if (c == '%' && i + 2 < end && hex(start[i + 1]) >= 0 && hex(start[i + 2]) >= 0) {
                c = (char)(hex(start[i + 1]) * 16 + hex(start[i + 2]));
                i += 2;
            }
            out[n++] = c;
        }
    }
    out[n] = 0;
    sanitize_filename(out);
    if (!out[0]) snprintf(out, size, "download.bin");
}

bool has_extension(const char *name, const char *ext)
{
    size_t n = strlen(name), e = strlen(ext);
    return n > e && !strcasecmp(name + n - e, ext);
}

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t align64(uint64_t v)
{
    return (v + 63) & ~63ULL;
}

bool cia_read_info(const char *path, uint64_t *titleId, uint16_t *version)
{
    uint8_t header[0x20], tmd[0x240];
    bool ok = false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (fread(header, 1, sizeof(header), f) == sizeof(header) && le32(header) == 0x2020) {
        uint64_t offset = align64(0x2020) + align64(le32(header + 0x08)) + align64(le32(header + 0x0C));
        if (offset < 0x1000000 && !fseek(f, (long)offset, SEEK_SET) &&
            fread(tmd, 1, sizeof(tmd), f) == sizeof(tmd)) {
            /* signature type is big-endian: 0x0001000x */
            size_t body = 0;
            if (tmd[0] == 0 && tmd[1] == 1 && tmd[2] == 0) {
                switch (tmd[3]) {
                case 0: case 3: body = 0x240; break;
                case 1: case 4: body = 0x140; break;
                case 2: case 5: body = 0x80; break;
                }
            }
            if (body) {
                uint8_t data[0xA0];
                if (!fseek(f, (long)(offset + body), SEEK_SET) &&
                    fread(data, 1, sizeof(data), f) == sizeof(data)) {
                    uint64_t id = 0;
                    for (int i = 0; i < 8; i++) id = id << 8 | data[0x4C + i];
                    *titleId = id;
                    if (version) *version = (uint16_t)(data[0x9C] << 8 | data[0x9D]);
                    ok = true;
                }
            }
        }
    }
    fclose(f);
    return ok;
}
