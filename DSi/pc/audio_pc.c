// audio vacio para la build de pruebas en PC
#include "../source/audio.h"
#include <stdio.h>
int g_sfxCount[SND_COUNT];
void audio_init(void) {}
void sfx_play(int id) { if (id >= 0 && id < SND_COUNT) g_sfxCount[id]++; }
void music_play(const char *t) { if (t && t[0]) fprintf(stderr, "  [musica] %s\n", t); }
void music_update(void) {}

void audio_set_volume(int mus, int sfx) { (void)mus; (void)sfx; }
