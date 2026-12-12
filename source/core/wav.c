#include "wav.h"

#include <string.h>

static uint32_t le(const uint8_t *p, int n)
{
    uint32_t value = 0;
    while (n--) value = value << 8 | p[n];
    return value;
}

bool wav_open(FILE *f, WavInfo *out)
{
    uint8_t head[12], chunk[8], format[16];
    memset(out, 0, sizeof(*out));
    if (fread(head, 1, 12, f) != 12 || memcmp(head, "RIFF", 4) || memcmp(head + 8, "WAVE", 4)) return false;
    bool known = false;
    for (int i = 0; i < 64 && fread(chunk, 1, 8, f) == 8; i++) {
        uint32_t size = le(chunk + 4, 4);
        if (!memcmp(chunk, "data", 4)) {
            out->length = size;
            return known;
        }
        uint32_t skip = size + (size & 1);
        if (!memcmp(chunk, "fmt ", 4)) {
            if (size < 16 || fread(format, 1, 16, f) != 16) return false;
            out->channels = (int)le(format + 2, 2);
            out->rate = le(format + 4, 4);
            out->bits = (int)le(format + 14, 2);
            uint32_t kind = le(format, 2);
            known = (kind == 1 || kind == 0xFFFE) && (out->channels == 1 || out->channels == 2) &&
                    (out->bits == 8 || out->bits == 16) && out->rate >= 4000 && out->rate <= 48000;
            if (!known) return false;
            skip -= 16;
        }
        if (skip > 0x7FFFFFFF || fseek(f, (long)skip, SEEK_CUR)) return false;
    }
    return false;
}
