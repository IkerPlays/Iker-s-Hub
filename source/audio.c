#include "audio.h"
#include "config.h"
#include "core/util.h"
#include "core/wav.h"
#include "fsutil.h"

#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_SIMD
#include "dr_mp3.h"

#define BUFFERS 4
#define FRAMES 4096
#define BUFFER_BYTES (FRAMES * 2 * sizeof(int16_t))
#define SFX_SAMPLES (SYNTH_RATE / 2)
#define SFX_CHANNEL 1 /* and the next one */

typedef enum { SRC_NONE, SRC_TUNE, SRC_WAV, SRC_MP3 } Source;

static bool ready;
static Thread thread;
static volatile bool quit;
static LightLock lock;
static char wanted[128]; /* g_config.music, under the lock */
static bool changed;
static float volume = 0.7f;

static ndspWaveBuf music[BUFFERS], sfx[SFX_COUNT], playing[2];
static int16_t *musicData, *sfxData;
static int nextChannel;

/* only the thread touches these */
static Source source;
static Synth synth;
static FILE *wav;
static WavInfo wavInfo;
static uint32_t wavLeft;
static drmp3 mp3;
static int channels = 1;
static char songs[MUSIC_MAX][96];
static int songCount, song;

static int by_name(const void *a, const void *b) { return strcasecmp(a, b); }

int audio_songs(char names[][96], int max)
{
    int count = 0;
    DIR *dir = opendir(MUSIC_DIR);
    if (!dir) return 0;
    struct dirent *e;
    while (count < max && (e = readdir(dir)))
        if (e->d_name[0] != '.' && strlen(e->d_name) < 96 &&
            (has_extension(e->d_name, ".mp3") || has_extension(e->d_name, ".wav")))
            strcpy(names[count++], e->d_name);
    closedir(dir);
    qsort(names, count, 96, by_name);
    return count;
}

static void close_source(void)
{
    if (source == SRC_MP3) drmp3_uninit(&mp3);
    if (wav) fclose(wav);
    wav = NULL;
    source = SRC_NONE;
}

static void channel(uint32_t rate, int count)
{
    channels = count;
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetRate(0, (float)rate);
    ndspChnSetFormat(0, count == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
    float mix[12] = { volume, volume };
    ndspChnSetMix(0, mix);
}

static bool open_song(const char *name)
{
    char path[PATH_LEN];
    snprintf(path, sizeof(path), "%s/%s", MUSIC_DIR, name);
    close_source();
    if (has_extension(name, ".mp3")) {
        if (!drmp3_init_file(&mp3, path, NULL)) return false;
        source = SRC_MP3;
        if (mp3.channels < 1 || mp3.channels > 2) {
            close_source();
            return false;
        }
        channel(mp3.sampleRate, (int)mp3.channels);
        return true;
    }
    wav = fopen(path, "rb");
    if (!wav || !wav_open(wav, &wavInfo)) {
        close_source();
        return false;
    }
    source = SRC_WAV;
    wavLeft = wavInfo.length;
    channel(wavInfo.rate, wavInfo.channels);
    return true;
}

/* The next song that opens, starting with songs[song]; none leaves silence. */
static void open_next(void)
{
    for (int i = 0; i < songCount; i++, song = (song + 1) % songCount)
        if (open_song(songs[song])) return;
    close_source();
}

/* "off", "tune:N", "sd:*" (all of them in turn) or "sd:name" */
static void start(const char *what)
{
    close_source();
    songCount = 0;
    if (!strcmp(what, "off")) {
        ndspChnReset(0);
    } else if (!strncmp(what, "sd:", 3)) {
        if (!strcmp(what + 3, "*")) {
            songCount = audio_songs(songs, MUSIC_MAX);
        } else {
            snprintf(songs[0], sizeof(songs[0]), "%s", what + 3);
            songCount = 1;
        }
        song = 0;
        if (songCount) open_next();
    }
    if (strcmp(what, "off") && source == SRC_NONE) {
        /* a tune of the app's, also when the card has nothing to play */
        synth_start(&synth, !strncmp(what, "tune:", 5) ? atoi(what + 5) : 0);
        source = SRC_TUNE;
        channel(SYNTH_RATE, 1);
    }
}

/* Frames written into out. */
static size_t fill(int16_t *out)
{
    switch (source) {
    case SRC_TUNE:
        synth_render(&synth, out, FRAMES);
        return FRAMES;
    case SRC_MP3:
        return (size_t)drmp3_read_pcm_frames_s16(&mp3, FRAMES, out);
    case SRC_WAV: {
        size_t frame = (size_t)wavInfo.channels * (wavInfo.bits / 8);
        size_t want = wavLeft / frame < FRAMES ? wavLeft / frame : FRAMES;
        size_t got = fread(out, frame, want, wav);
        wavLeft -= (uint32_t)(got * frame);
        if (wavInfo.bits == 8)
            /* from the back, so nothing is written over before it is read */
            for (size_t i = got * wavInfo.channels; i-- > 0;)
                out[i] = (int16_t)((((const uint8_t *)out)[i] - 128) * 256);
        return got;
    }
    default:
        return 0;
    }
}

static void run(void *arg)
{
    (void)arg;
    while (!quit) {
        char what[128] = "";
        LightLock_Lock(&lock);
        if (changed) snprintf(what, sizeof(what), "%s", wanted);
        changed = false;
        LightLock_Unlock(&lock);
        if (what[0]) {
            ndspChnWaveBufClear(0);
            start(what);
            for (int i = 0; i < BUFFERS; i++) music[i].status = NDSP_WBUF_FREE;
        }
        for (int i = 0; i < BUFFERS && source != SRC_NONE; i++) {
            if (music[i].status != NDSP_WBUF_FREE && music[i].status != NDSP_WBUF_DONE) continue;
            int16_t *out = musicData + (size_t)i * FRAMES * 2;
            size_t frames = fill(out);
            if (!frames) {
                /* the song ended: the next one, once what is queued has played */
                bool busy = false;
                for (int k = 0; k < BUFFERS; k++)
                    busy |= music[k].status == NDSP_WBUF_QUEUED || music[k].status == NDSP_WBUF_PLAYING;
                if (busy) break;
                if (songCount) {
                    song = (song + 1) % songCount;
                    open_next();
                } else {
                    close_source();
                }
                break;
            }
            DSP_FlushDataCache(out, frames * channels * sizeof(int16_t));
            music[i] = (ndspWaveBuf){ .data_vaddr = out, .nsamples = (u32)frames };
            ndspChnWaveBufAdd(0, &music[i]);
        }
        svcSleepThread(15 * 1000 * 1000LL);
    }
    close_source();
}

bool audio_init(void)
{
    mkdir(MUSIC_DIR, 0777);
    if (R_FAILED(ndspInit())) return false;
    musicData = linearAlloc(BUFFERS * BUFFER_BYTES);
    sfxData = linearAlloc(SFX_COUNT * SFX_SAMPLES * sizeof(int16_t));
    if (!musicData || !sfxData) {
        linearFree(musicData);
        linearFree(sfxData);
        ndspExit();
        return false;
    }
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    for (int i = 0; i < SFX_COUNT; i++) {
        int16_t *out = sfxData + (size_t)i * SFX_SAMPLES;
        size_t n = synth_sfx((Sfx)i, out, SFX_SAMPLES);
        DSP_FlushDataCache(out, n * sizeof(int16_t));
        sfx[i] = (ndspWaveBuf){ .data_vaddr = out, .nsamples = (u32)n };
    }
    for (int c = SFX_CHANNEL; c < SFX_CHANNEL + 2; c++) {
        ndspChnReset(c);
        ndspChnSetInterp(c, NDSP_INTERP_LINEAR);
        ndspChnSetRate(c, SYNTH_RATE);
        ndspChnSetFormat(c, NDSP_FORMAT_MONO_PCM16);
    }
    LightLock_Init(&lock);
    ready = true;
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    thread = threadCreate(run, NULL, 64 * 1024, priority - 1, -2, false);
    return true;
}

void audio_exit(void)
{
    if (!ready) return;
    quit = true;
    if (thread) {
        threadJoin(thread, U64_MAX);
        threadFree(thread);
    }
    for (int c = 0; c < 3; c++) ndspChnWaveBufClear(c);
    ndspExit();
    linearFree(musicData);
    linearFree(sfxData);
    ready = false;
}

bool audio_ready(void) { return ready; }

void audio_apply(void)
{
    if (!ready) return;
    LightLock_Lock(&lock);
    volume = g_config.musicVolume / 100.0f;
    float mix[12] = { volume, volume };
    ndspChnSetMix(0, mix);
    /* a change of volume alone does not start the tune again */
    if (strcmp(wanted, g_config.music)) {
        snprintf(wanted, sizeof(wanted), "%s", g_config.music);
        changed = true;
    }
    LightLock_Unlock(&lock);
}

void audio_sfx(Sfx which)
{
    if (!ready || !g_config.sounds) return;
    int c = SFX_CHANNEL + nextChannel;
    nextChannel = !nextChannel;
    ndspChnWaveBufClear(c);
    /* each sound has one buffer: a copy per channel so both can hold it */
    playing[c - SFX_CHANNEL] = sfx[which];
    ndspChnWaveBufAdd(c, &playing[c - SFX_CHANNEL]);
}
