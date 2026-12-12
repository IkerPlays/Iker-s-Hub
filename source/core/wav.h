/* Where the sound is inside a WAV file. Portable. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    uint32_t rate;
    int channels;    /* 1 or 2 */
    int bits;        /* 8 or 16 */
    uint32_t length; /* bytes of sound, from where the file is left */
} WavInfo;

/* Leaves the file at the first byte of sound. false if it is not plain PCM. */
bool wav_open(FILE *f, WavInfo *out);
