/* Background music and button sounds. The music is the app's own tunes or the
   WAV and MP3 files of SD:/3ds/IkersHub/music/. */
#pragma once
#include "app.h"
#include "core/synth.h"

#ifndef MUSIC_DIR
#define MUSIC_DIR APP_DIR "/music"
#endif
#define MUSIC_MAX 64

/* false without the DSP firmware dump; everything else then does nothing. */
bool audio_init(void);
void audio_exit(void);
bool audio_ready(void);

/* Takes g_config: the track, the volume and whether there are sounds. */
void audio_apply(void);
void audio_sfx(Sfx which);

/* The files of MUSIC_DIR, sorted. Returns how many. */
int audio_songs(char names[][96], int max);
