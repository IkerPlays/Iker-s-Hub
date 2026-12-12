#include "synth.h"

#include <math.h>
#include <string.h>

#define PI 3.14159265f
#define BARS 8
#define TICKS (BARS * 8) /* eighth notes */
#define TABLE 1024

enum { LEAD, PAD, BASS };

/* MIDI note numbers; 0 is a rest, so the note before keeps ringing. */
typedef struct {
    const char *name;
    int bpm;
    uint8_t chords[BARS][4];
    uint8_t bass[BARS];
    uint8_t lead[TICKS];
} Tune;

static const Tune TUNES[SYNTH_TRACKS] = {
    { "Paseo", 92,
      { { 60, 64, 67, 71 }, { 57, 60, 64, 67 }, { 62, 65, 69, 72 }, { 55, 59, 62, 65 },
        { 60, 64, 67, 71 }, { 64, 67, 71, 74 }, { 65, 69, 72, 76 }, { 55, 60, 62, 65 } },
      { 48, 45, 50, 43, 48, 52, 53, 43 },
      { 76, 0, 0, 79, 0, 74, 0, 0,   72, 0, 76, 0, 0, 0, 69, 0,
        74, 0, 0, 77, 0, 76, 74, 0,  71, 0, 0, 0, 67, 0, 71, 0,
        76, 0, 79, 0, 83, 0, 0, 81,  79, 0, 0, 74, 0, 0, 76, 0,
        81, 0, 0, 79, 0, 77, 0, 76,  74, 0, 72, 0, 74, 0, 0, 0 } },
    { "Noche", 72,
      { { 53, 57, 60, 64 }, { 52, 55, 59, 62 }, { 50, 53, 57, 60 }, { 48, 52, 55, 59 },
        { 53, 57, 60, 64 }, { 55, 59, 62, 64 }, { 57, 60, 64, 67 }, { 55, 60, 62, 65 } },
      { 41, 40, 38, 36, 41, 43, 45, 43 },
      { 72, 0, 0, 0, 76, 0, 0, 0,    71, 0, 0, 0, 0, 0, 67, 0,
        69, 0, 0, 0, 72, 0, 74, 0,   71, 0, 0, 0, 0, 0, 0, 0,
        72, 0, 0, 76, 0, 0, 79, 0,   74, 0, 0, 0, 71, 0, 0, 0,
        72, 0, 76, 0, 0, 0, 74, 0,   72, 0, 0, 0, 0, 0, 0, 0 } },
    { "Marea", 108,
      { { 55, 59, 62, 66 }, { 52, 55, 59, 62 }, { 60, 64, 67, 71 }, { 62, 66, 69, 72 },
        { 59, 62, 66, 69 }, { 52, 55, 59, 62 }, { 57, 60, 64, 67 }, { 62, 67, 69, 72 } },
      { 43, 40, 48, 50, 47, 40, 45, 50 },
      { 74, 0, 79, 0, 0, 78, 0, 74,  71, 0, 0, 74, 0, 0, 76, 0,
        79, 0, 76, 0, 0, 72, 0, 76,  78, 0, 0, 81, 0, 78, 0, 0,
        78, 0, 81, 0, 0, 83, 0, 81,  79, 0, 0, 76, 0, 71, 0, 0,
        72, 0, 76, 0, 79, 0, 0, 81,  79, 0, 78, 0, 74, 0, 0, 0 } },
};

static float table[TABLE];

static void prepare(void)
{
    if (table[TABLE / 4] > 0.5f) return;
    for (int i = 0; i < TABLE; i++) table[i] = sinf(2.0f * PI * i / TABLE);
}

static float wave(float phase) { return table[(int)(phase * TABLE) & (TABLE - 1)]; }

static uint32_t eighth(int track) { return (uint32_t)(SYNTH_RATE * 30 / TUNES[track].bpm); }

const char *synth_track_name(int track)
{
    return track >= 0 && track < SYNTH_TRACKS ? TUNES[track].name : "";
}

size_t synth_length(int track) { return (size_t)eighth(track) * TICKS; }

void synth_start(Synth *s, int track)
{
    prepare();
    memset(s, 0, sizeof(*s));
    s->track = track >= 0 && track < SYNTH_TRACKS ? track : 0;
}

static void note(Synth *s, int kind, int midi, float volume, float attack, float seconds)
{
    if (!midi) return;
    /* the quietest voice gives way */
    SynthVoice *voice = &s->voices[0];
    for (int i = 1; i < SYNTH_VOICES; i++)
        if (s->voices[i].level + s->voices[i].target < voice->level + voice->target) voice = &s->voices[i];
    voice->kind = kind;
    voice->phase = 0;
    voice->step = 440.0f * powf(2.0f, (midi - 69) / 12.0f) / SYNTH_RATE;
    voice->level = 0;
    voice->target = volume;
    voice->attack = volume / (attack * SYNTH_RATE);
    /* down to a thousandth in that time */
    voice->decay = powf(0.001f, 1.0f / (seconds * SYNTH_RATE));
}

static void tick(Synth *s)
{
    const Tune *t = &TUNES[s->track];
    int at = (int)(s->tick % TICKS), bar = at / 8, beat = at % 8;
    if (beat == 0)
        for (int i = 0; i < 4; i++) note(s, PAD, t->chords[bar][i], 0.055f, 0.35f, 4.0f);
    if (beat == 0 || beat == 5) note(s, BASS, t->bass[bar], beat ? 0.12f : 0.2f, 0.01f, 1.1f);
    if (beat == 3) note(s, BASS, t->bass[bar] + 7, 0.11f, 0.01f, 0.7f);
    note(s, LEAD, t->lead[at], 0.2f, 0.006f, 1.3f);
    s->tick++;
}

void synth_render(Synth *s, int16_t *out, size_t n)
{
    for (size_t k = 0; k < n; k++) {
        if (!s->left) {
            tick(s);
            s->left = eighth(s->track);
        }
        s->left--;
        float mix = 0, bright = 0;
        for (int i = 0; i < SYNTH_VOICES; i++) {
            SynthVoice *v = &s->voices[i];
            if (v->target > 0) {
                v->level += v->attack;
                if (v->level >= v->target) {
                    v->level = v->target;
                    v->target = 0;
                }
            } else if (v->level < 0.0005f) {
                v->level = 0;
                continue;
            } else {
                v->level *= v->decay;
            }
            float x = wave(v->phase);
            if (v->kind == LEAD) {
                /* like a soft mallet: a touch of two higher partials */
                x += 0.25f * wave(v->phase * 4) * v->level * 4 + 0.12f * wave(v->phase * 2);
                bright += x * v->level;
            } else {
                mix += x * v->level;
            }
            v->phase += v->step;
            if (v->phase >= 1) v->phase -= 1;
        }
        /* only the melody echoes */
        float echoed = s->echo[s->echoAt];
        s->echo[s->echoAt] = bright + echoed * 0.35f;
        if (++s->echoAt == SYNTH_ECHO) s->echoAt = 0;
        float sample = (mix + bright + echoed * 0.3f) * 1.4f;
        if (sample > 1) sample = 1;
        if (sample < -1) sample = -1;
        out[k] = (int16_t)(sample * 32000);
    }
}

size_t synth_sfx(Sfx which, int16_t *out, size_t max)
{
    /* up to three short notes each */
    static const struct {
        int notes[3];
        float length, volume;
    } sounds[SFX_COUNT] = {
        [SFX_MOVE] = { { 91 }, 0.045f, 0.22f },
        [SFX_SELECT] = { { 84, 91 }, 0.06f, 0.35f },
        [SFX_BACK] = { { 84, 77 }, 0.06f, 0.3f },
        [SFX_DONE] = { { 79, 84, 91 }, 0.09f, 0.35f },
        [SFX_ERROR] = { { 58, 52 }, 0.13f, 0.45f },
    };
    prepare();
    if (which < 0 || which >= SFX_COUNT) return 0;
    size_t length = (size_t)(sounds[which].length * SYNTH_RATE), used = 0;
    for (int i = 0; i < 3 && sounds[which].notes[i]; i++) {
        float step = 440.0f * powf(2.0f, (sounds[which].notes[i] - 69) / 12.0f) / SYNTH_RATE;
        float phase = 0;
        for (size_t k = 0; k < length && used < max; k++) {
            /* quick in, and out to silence, so it never clicks */
            float in = k < 64 ? k / 64.0f : 1.0f, fade = 1.0f - (float)k / length;
            float x = wave(phase) + 0.2f * wave(phase * 3);
            out[used++] = (int16_t)(x * in * fade * fade * sounds[which].volume * 26000);
            phase += step;
            if (phase >= 1) phase -= 1;
        }
    }
    return used;
}
