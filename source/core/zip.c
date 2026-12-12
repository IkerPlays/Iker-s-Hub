#include "zip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>

#define CHUNK 32768

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return le16(p) | (uint32_t)le16(p + 2) << 16; }

/* Rejects absolute paths, drive letters, backslashes and ".." parts. */
static bool safe_name(const char *name)
{
    if (!name[0] || name[0] == '/' || strchr(name, '\\') || strchr(name, ':')) return false;
    for (const char *p = name; p;) {
        if (!strncmp(p, "..", 2) && (p[2] == '/' || !p[2])) return false;
        p = strchr(p, '/');
        if (p) p++;
    }
    return true;
}

static void make_parents(char *path)
{
    char *start = strstr(path, ":/");
    start = start ? start + 2 : path + 1;
    for (char *p = strchr(start, '/'); p; p = strchr(p + 1, '/')) {
        *p = 0;
        mkdir(path, 0777);
        *p = '/';
    }
}

static const char *extract_one(FILE *zip, const char *path, int method, uint32_t packed,
                               uint32_t size, uint32_t crc, uint8_t *in, uint8_t *out,
                               ZipProgress progress, void *ctx, const char *name)
{
    FILE *file = fopen(path, "wb");
    if (!file) return "cannot create a file";
    z_stream stream;
    memset(&stream, 0, sizeof(stream));
    if (method == 8 && inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
        fclose(file);
        return "out of memory";
    }
    const char *failure = NULL;
    uint32_t left = packed, written = 0, check = crc32(0, NULL, 0);
    int status = Z_OK;
    while (!failure && (left || (method == 8 && status != Z_STREAM_END))) {
        size_t n = left < CHUNK ? left : CHUNK;
        if (n && fread(in, 1, n, zip) != n) { failure = "truncated ZIP"; break; }
        left -= (uint32_t)n;
        if (method == 0) {
            if (fwrite(in, 1, n, file) != n) failure = "write failed (SD full?)";
            check = crc32(check, in, n);
            written += (uint32_t)n;
        } else {
            stream.next_in = in;
            stream.avail_in = (uInt)n;
            do {
                stream.next_out = out;
                stream.avail_out = CHUNK;
                status = inflate(&stream, Z_NO_FLUSH);
                if (status != Z_OK && status != Z_STREAM_END && status != Z_BUF_ERROR) {
                    failure = "corrupt data";
                    break;
                }
                size_t got = CHUNK - stream.avail_out;
                if (got > size - written) { failure = "corrupt data"; break; }
                if (fwrite(out, 1, got, file) != got) { failure = "write failed (SD full?)"; break; }
                check = crc32(check, out, got);
                written += (uint32_t)got;
            } while (stream.avail_out == 0 && status != Z_STREAM_END);
            if (!left && status != Z_STREAM_END && !failure) failure = "truncated data";
        }
        if (!failure && progress && progress(ctx, name, written, size)) failure = "cancelled";
    }
    if (method == 8) inflateEnd(&stream);
    if (fclose(file) && !failure) failure = "write failed (SD full?)";
    if (!failure && (written != size || check != crc)) failure = "checksum mismatch";
    if (failure) remove(path);
    return failure;
}

bool zip_extract(const char *zipPath, const char *destDir, ZipProgress progress, void *ctx,
                 char *error, size_t errorSize)
{
    const char *failure = NULL;
    uint8_t *tail = NULL, *in = malloc(CHUNK), *out = malloc(CHUNK);
    FILE *zip = fopen(zipPath, "rb");
    long length;
    if (!zip || !in || !out) { failure = "cannot open the ZIP"; goto done; }
    if (fseek(zip, 0, SEEK_END) || (length = ftell(zip)) < 22) { failure = "not a ZIP"; goto done; }

    size_t tailSize = length < 65557 ? (size_t)length : 65557;
    tail = malloc(tailSize);
    if (!tail || fseek(zip, length - (long)tailSize, SEEK_SET) || fread(tail, 1, tailSize, zip) != tailSize) {
        failure = "cannot read the ZIP";
        goto done;
    }
    long end = -1;
    for (long i = (long)tailSize - 22; i >= 0; i--)
        if (le32(tail + i) == 0x06054b50) { end = i; break; }
    if (end < 0) { failure = "not a ZIP"; goto done; }
    unsigned entries = le16(tail + end + 10);
    uint32_t offset = le32(tail + end + 16);
    if (entries == 0xFFFF || offset == 0xFFFFFFFF) { failure = "ZIP64 is not supported"; goto done; }

    mkdir(destDir, 0777);
    for (unsigned e = 0; e < entries && !failure; e++) {
        uint8_t central[46], local[30];
        char name[512], path[1024];
        if (fseek(zip, (long)offset, SEEK_SET) || fread(central, 1, 46, zip) != 46 ||
            le32(central) != 0x02014b50) { failure = "corrupt ZIP"; break; }
        unsigned flags = le16(central + 8), method = le16(central + 10);
        uint32_t crc = le32(central + 16), packed = le32(central + 20), size = le32(central + 24);
        unsigned nameLen = le16(central + 28), extra = le16(central + 30), comment = le16(central + 32);
        uint32_t localOffset = le32(central + 42);
        if (nameLen >= sizeof(name) || fread(name, 1, nameLen, zip) != nameLen) { failure = "name too long"; break; }
        name[nameLen] = 0;
        offset += 46 + nameLen + extra + comment;

        if (!safe_name(name)) { failure = "unsafe path inside the ZIP"; break; }
        if (flags & 1) { failure = "encrypted ZIPs are not supported"; break; }
        if (method != 0 && method != 8) { failure = "unsupported compression"; break; }
        if (packed == 0xFFFFFFFF || size == 0xFFFFFFFF) { failure = "ZIP64 is not supported"; break; }
        if ((size_t)snprintf(path, sizeof(path), "%s/%s", destDir, name) >= sizeof(path)) { failure = "path too long"; break; }
        make_parents(path);
        if (name[nameLen - 1] == '/') continue;

        if (fseek(zip, (long)localOffset, SEEK_SET) || fread(local, 1, 30, zip) != 30 ||
            le32(local) != 0x04034b50 ||
            fseek(zip, le16(local + 26) + le16(local + 28), SEEK_CUR)) { failure = "corrupt ZIP"; break; }
        failure = extract_one(zip, path, (int)method, packed, size, crc, in, out, progress, ctx, name);
    }

done:
    if (zip) fclose(zip);
    free(tail);
    free(in);
    free(out);
    if (failure && errorSize) snprintf(error, errorSize, "%s", failure);
    return !failure;
}
