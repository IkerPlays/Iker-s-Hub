#include "images.h"
#include "net.h"
#include "ui.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 8192
#include "stb_image.h"

#define CACHE_DIR APP_DIR "/cache"
#define SLOTS 40
#define MAX_BIG 6          /* screenshots kept in graphics memory */
#define FILE_MAX (1024 * 1024)

typedef enum { FREE, WANTED, LOADING, DECODED, READY, FAILED } State;

typedef struct {
    State state;
    char *url;
    uint32_t used;   /* frame it was last asked for */
    u64 retryAt;
    u8 *pixels;      /* DECODED: waiting to become a texture */
    int width, height;
    C3D_Tex tex;
    Tex3DS_SubTexture sub;
} Slot;

static Slot slots[SLOTS];
static LightLock lock;
static Thread worker;
static bool stopping;

static uint64_t hash(const char *text)
{
    uint64_t h = 1469598103934665603ULL;
    for (; *text; text++) h = (h ^ (unsigned char)*text) * 1099511628211ULL;
    return h;
}

static u8 *read_cache(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    u8 *data = NULL;
    if (!fseek(f, 0, SEEK_END)) {
        long n = ftell(f);
        if (n > 0 && n <= FILE_MAX && !fseek(f, 0, SEEK_SET) && (data = malloc(n))) {
            if (fread(data, 1, n, f) == (size_t)n) *size = n;
            else { free(data); data = NULL; }
        }
    }
    fclose(f);
    return data;
}

static void write_cache(const char *path, const void *data, size_t size)
{
    char temp[PATH_LEN];
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    FILE *f = fopen(temp, "wb");
    if (!f) return;
    bool ok = fwrite(data, 1, size, f) == size;
    if (fclose(f)) ok = false;
    if (ok) {
        remove(path);
        ok = !rename(temp, path);
    }
    if (!ok) remove(temp);
}

/* Fills the slot from the SD card or the network. */
static void load(Slot *slot)
{
    char path[PATH_LEN];
    snprintf(path, sizeof(path), CACHE_DIR "/%016llx.png", (unsigned long long)hash(slot->url));
    size_t size = 0;
    u8 *data = read_cache(path, &size);
    bool cached = data != NULL, interrupted = false;
    if (!cached) net_fetch_quiet(slot->url, (char **)&data, &size, &interrupted);

    int w = 0, h = 0, channels;
    /* a huge one is not even decoded */
    u8 *pixels = data && size <= FILE_MAX && stbi_info_from_memory(data, (int)size, &w, &h, &channels) &&
                         w >= 1 && h >= 1 && w <= 512 && h <= 256
        ? stbi_load_from_memory(data, (int)size, &w, &h, &channels, 4) : NULL;
    if (pixels && !cached) write_cache(path, data, size);
    if (!pixels && cached) remove(path);
    free(data);

    LightLock_Lock(&lock);
    slot->pixels = pixels;
    slot->width = w;
    slot->height = h;
    if (pixels) {
        slot->state = DECODED;
    } else if (interrupted || cached) {
        slot->state = WANTED;
    } else {
        slot->state = FAILED;
        slot->retryAt = osGetTime() + 30000;
    }
    LightLock_Unlock(&lock);
}

static void run(void *arg)
{
    (void)arg;
    while (!__atomic_load_n(&stopping, __ATOMIC_SEQ_CST)) {
        Slot *next = NULL;
        LightLock_Lock(&lock);
        /* what is on screen now comes first */
        for (int i = 0; i < SLOTS; i++)
            if (slots[i].state == WANTED && (!next || slots[i].used > next->used)) next = &slots[i];
        if (next) next->state = LOADING;
        LightLock_Unlock(&lock);
        if (next) load(next);
        else svcSleepThread(50 * 1000 * 1000LL);
    }
}

void images_start(void)
{
    LightLock_Init(&lock);
    mkdir(CACHE_DIR, 0777);
    stopping = false;
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    worker = threadCreate(run, NULL, 64 * 1024, priority + 1, -2, false);
}

static void release(Slot *slot)
{
    if (slot->state == READY) C3D_TexDelete(&slot->tex);
    if (slot->pixels) stbi_image_free(slot->pixels);
    free(slot->url);
    memset(slot, 0, sizeof(*slot));
}

void images_stop(void)
{
    __atomic_store_n(&stopping, true, __ATOMIC_SEQ_CST);
    net_stop_background();
    if (worker) {
        threadJoin(worker, U64_MAX);
        threadFree(worker);
        worker = NULL;
    }
    for (int i = 0; i < SLOTS; i++) release(&slots[i]);
}

static bool upload(Slot *slot);

#define FILE_PICTURE_MAX (8 * 1024 * 1024)
#define PIXELS_MAX (4 * 1000 * 1000) /* 16 MB once decoded */

bool images_file(const char *path, C3D_Tex *tex, Tex3DS_SubTexture *sub, int *width, int *height)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    u8 *data = NULL, *pixels = NULL;
    long n = 0;
    if (!fseek(f, 0, SEEK_END) && (n = ftell(f)) > 0 && n <= FILE_PICTURE_MAX && !fseek(f, 0, SEEK_SET) &&
        (data = malloc(n)) && fread(data, 1, n, f) != (size_t)n) {
        free(data);
        data = NULL;
    }
    fclose(f);
    int w = 0, h = 0, channels;
    if (data && stbi_info_from_memory(data, (int)n, &w, &h, &channels) && w > 0 && h > 0 &&
        (int64_t)w * h <= PIXELS_MAX)
        pixels = stbi_load_from_memory(data, (int)n, &w, &h, &channels, 4);
    free(data);
    if (!pixels) return false;
    *width = w;
    *height = h;

    /* smaller, averaging whole blocks, until it fits the top screen */
    int step = 1;
    while (w / step > 400 || h / step > 240) step++;
    int sw = w / step > 0 ? w / step : 1, sh = h / step > 0 ? h / step : 1;
    if (step > 1)
        for (int y = 0; y < sh; y++)
            for (int x = 0; x < sw; x++) {
                unsigned sum[4] = { 0 }, count = 0;
                for (int dy = 0; dy < step && y * step + dy < h; dy++)
                    for (int dx = 0; dx < step && x * step + dx < w; dx++, count++) {
                        const u8 *p = pixels + ((size_t)(y * step + dy) * w + x * step + dx) * 4;
                        for (int c = 0; c < 4; c++) sum[c] += p[c];
                    }
                /* it is written behind what is still to be read */
                u8 *out = pixels + ((size_t)y * sw + x) * 4;
                for (int c = 0; c < 4; c++) out[c] = (u8)(sum[c] / count);
            }
    Slot slot = { .pixels = pixels, .width = sw, .height = sh };
    bool ok = upload(&slot);
    stbi_image_free(pixels);
    if (ok) {
        *tex = slot.tex;
        *sub = slot.sub;
    }
    return ok;
}

int images_clear_cache(void)
{
    DIR *dir = opendir(CACHE_DIR);
    if (!dir) return 0;
    int count = 0;
    struct dirent *e;
    while ((e = readdir(dir))) {
        if (e->d_name[0] == '.') continue;
        char path[PATH_LEN];
        snprintf(path, sizeof(path), CACHE_DIR "/%s", e->d_name);
        if (!unlink(path)) count++;
    }
    closedir(dir);
    return count;
}

static int power_of_two(int n)
{
    int p = 8;
    while (p < n) p *= 2;
    return p;
}

/* The graphics chip wants 8x8 tiles in Z order, and alpha first. */
static bool upload(Slot *slot)
{
    int tw = power_of_two(slot->width), th = power_of_two(slot->height);
    if (!C3D_TexInit(&slot->tex, tw, th, GPU_RGBA8)) return false;
    u32 *out = slot->tex.data;
    memset(out, 0, (size_t)tw * th * 4);
    static const u8 order[8] = { 0, 1, 4, 5, 16, 17, 20, 21 };
    const u8 *in = slot->pixels;
    for (int y = 0; y < slot->height; y++)
        for (int x = 0; x < slot->width; x++, in += 4) {
            u32 tile = (u32)((y >> 3) * (tw >> 3) + (x >> 3));
            u32 at = tile * 64 + order[x & 7] + order[y & 7] * 2;
            out[at] = (u32)in[0] << 24 | (u32)in[1] << 16 | (u32)in[2] << 8 | in[3];
        }
    C3D_TexFlush(&slot->tex);
    C3D_TexSetFilter(&slot->tex, GPU_LINEAR, GPU_LINEAR);
    slot->sub = (Tex3DS_SubTexture){
        .width = (u16)slot->width, .height = (u16)slot->height,
        .left = 0.0f, .top = 1.0f,
        .right = (float)slot->width / tw, .bottom = 1.0f - (float)slot->height / th
    };
    return true;
}

/* Only pictures not drawn in this frame may go. */
static bool evictable(const Slot *slot)
{
    return slot->state != FREE && slot->state != LOADING && slot->used != ui_frame();
}

static Slot *oldest(bool big)
{
    Slot *found = NULL;
    for (int i = 0; i < SLOTS; i++) {
        Slot *s = &slots[i];
        if (!evictable(s) || (big && !(s->state == READY && s->width > 64))) continue;
        if (!found || s->used < found->used) found = s;
    }
    return found;
}

bool images_get(const char *url, C2D_Image *out, bool *failed)
{
    if (failed) *failed = false;
    if (!url || !worker) return false;
    bool ready = false;
    LightLock_Lock(&lock);
    Slot *slot = NULL, *empty = NULL;
    for (int i = 0; i < SLOTS && !slot; i++) {
        if (slots[i].state == FREE) empty = &slots[i];
        else if (!strcmp(slots[i].url, url)) slot = &slots[i];
    }
    if (!slot) {
        if (!empty && (empty = oldest(false))) release(empty);
        if (empty && (empty->url = strdup(url))) {
            empty->state = WANTED;
            empty->used = ui_frame();
        }
    } else {
        slot->used = ui_frame();
        if (slot->state == FAILED && osGetTime() >= slot->retryAt) slot->state = WANTED;
        if (slot->state == DECODED) {
            if (slot->width > 64) {
                int big = 0;
                for (int i = 0; i < SLOTS; i++)
                    if (slots[i].state == READY && slots[i].width > 64) big++;
                Slot *old = big >= MAX_BIG ? oldest(true) : NULL;
                if (old) release(old);
            }
            bool ok = upload(slot);
            stbi_image_free(slot->pixels);
            slot->pixels = NULL;
            slot->state = ok ? READY : FAILED;
            slot->retryAt = osGetTime() + 30000;
        }
        if (slot->state == READY) {
            out->tex = &slot->tex;
            out->subtex = &slot->sub;
            ready = true;
        }
        if (failed) *failed = slot->state == FAILED;
    }
    LightLock_Unlock(&lock);
    return ready;
}
