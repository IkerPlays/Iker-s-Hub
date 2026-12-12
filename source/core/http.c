#include "http.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void decode(const char *in, size_t n, char *out, size_t size)
{
    size_t used = 0;
    for (size_t i = 0; i < n && used + 1 < size; i++) {
        char c = in[i];
        if (c == '%' && i + 2 < n && hex_digit(in[i + 1]) >= 0 && hex_digit(in[i + 2]) >= 0) {
            c = (char)(hex_digit(in[i + 1]) * 16 + hex_digit(in[i + 2]));
            i += 2;
        }
        out[used++] = c;
    }
    out[used] = 0;
}

bool http_parse(const char *head, HttpRequest *out)
{
    memset(out, 0, sizeof(*out));
    const char *space = strchr(head, ' ');
    if (!space || space == head || (size_t)(space - head) >= sizeof(out->method)) return false;
    memcpy(out->method, head, space - head);
    const char *target = space + 1;
    size_t length = strcspn(target, " \r\n");
    if (target[length] != ' ' || target[0] != '/') return false;
    const char *query = memchr(target, '?', length);
    size_t path = query ? (size_t)(query - target) : length;
    if (path >= sizeof(out->path)) return false;
    memcpy(out->path, target, path);

    const char *end = target + length;
    for (const char *at = query ? query + 1 : end; at < end;) {
        const char *next = memchr(at, '&', end - at);
        if (!next) next = end;
        if (!strncmp(at, "name=", 5)) {
            char name[256];
            decode(at + 5, next - at - 5, name, sizeof(name));
            /* only the last part, whatever the other side sends */
            const char *last = name;
            for (const char *p = name; *p; p++)
                if (*p == '/' || *p == '\\') last = p + 1;
            snprintf(out->name, sizeof(out->name), "%s", last);
            sanitize_filename(out->name);
            if (!strcmp(out->name, ".") || !strcmp(out->name, "..")) out->name[0] = 0;
        } else if (!strncmp(at, "code=", 5)) {
            decode(at + 5, next - at - 5, out->code, sizeof(out->code));
        }
        at = next + 1;
    }

    for (const char *line = strchr(target, '\n'); line; line = strchr(line, '\n')) {
        line++;
        if (strncasecmp(line, "Content-Length:", 15)) continue;
        const char *value = line + 15;
        while (*value == ' ') value++;
        if (*value < '0' || *value > '9') return false;
        out->length = strtoull(value, NULL, 10);
        out->hasLength = true;
    }
    return true;
}
