/* The app's own music and sounds, made as they play: no files, no one else's
   tunes. Mono 16 bit at SYNTH_RATE. Portable. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define SYNTH_RATE 22050
#define SYNTH_TRACKS 3
#define SYNTH_VOICES 12
#define SYNTH_ECHO (SYNTH_RATE / 3)

typedef enum { SFX_MOVE, SFX_SELECT, SFX_BACK, SFX_DONE, SFX_ERROR, SFX_COUNT } Sfx;

typedef struct {
    float phase, step, level, decay, attack, target;
    int kind;
} SynthVoice;

typedef struct {
    int track;
    uint32_t tick;    /* eighth notes played */
    uint32_t left;    /* samples until the next one */
    SynthVoice voices[SYNTH_VOICES];
    float echo[SYNTH_ECHO];
    int echoAt;
} Synth;

const char *synth_track_name(int track);
void synth_start(Synth *s, int track);
/* Goes round for ever. */
void synth_render(Synth *s, int16_t *out, size_t n);
/* Samples of the whole tune, once. */
size_t synth_length(int track);

/* Writes the sound and returns its samples, never more than max. */
size_t synth_sfx(Sfx which, int16_t *out, size_t max);
