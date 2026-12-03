#include "hm.h"
#include "audio.h"
#include <stdlib.h>
#include <string.h>

static u8 *g_sfx[SND_COUNT];
static u32 g_sfxLen[SND_COUNT];

#define SFX_RATE 16000
#define MUS_RATE 11025
#define RING 32768              // 3 s de musica
#define TICKS_PER_SEC 32728     // BUS_CLOCK / 1024

static u8 g_ring[RING] __attribute__((aligned(32)));
static FILE *g_mus;
static int g_musCh = -1;
static u32 g_written;           // muestras escritas al buffer desde el inicio
static char g_track[32];
static int g_volMus = 90, g_volSfx = 100;  // 0..127

void audio_set_volume(int mus, int sfx) {
    g_volMus = mus * 127 / 10; g_volSfx = sfx * 127 / 10;
    if (g_musCh >= 0) soundSetVolume(g_musCh, g_volMus);
}

void audio_init(void) {
    soundEnable();
    for (int i = 0; i < SND_COUNT; i++) {
        char p[48];
        sprintf(p, "nitro:/snd/%d.raw", i);
        FILE *f = fopen(p, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long n = ftell(f) & ~3;
        fseek(f, 0, SEEK_SET);
        g_sfx[i] = malloc(n);
        if (g_sfx[i]) { fread(g_sfx[i], 1, n, f); g_sfxLen[i] = n; DC_FlushRange(g_sfx[i], n); }
        fclose(f);
    }
}

void sfx_play(int id) {
    if (id < 0 || id >= SND_COUNT || !g_sfx[id] || !g_volSfx) return;
    soundPlaySample(g_sfx[id], SoundFormat_8Bit, g_sfxLen[id], SFX_RATE, g_volSfx, 64, false, 0);
}

static u32 timer_ticks(void) {
    return TIMER_DATA(0) | ((u32)TIMER_DATA(1) << 16);
}

static void fill(u32 upto) {
    while (g_written < upto) {
        u32 off = g_written % RING;
        u32 n = RING - off;
        if (n > 2048) n = 2048;
        size_t r = fread(g_ring + off, 1, n, g_mus);
        if (r < n) { fseek(g_mus, 0, SEEK_SET); if (!r) continue; }  // la pista vuelve a empezar
        DC_FlushRange(g_ring + off, r);
        g_written += r;
    }
}

void music_play(const char *track) {
    if (track && !strcmp(track, g_track) && g_mus) return;
    if (g_musCh >= 0) soundKill(g_musCh);
    g_musCh = -1;
    if (g_mus) fclose(g_mus);
    g_mus = NULL;
    g_track[0] = 0;
    if (!track || !track[0]) return;
    char p[64];
    snprintf(p, sizeof p, "nitro:/mus/%s.raw", track);
    g_mus = fopen(p, "rb");
    if (!g_mus) return;
    snprintf(g_track, sizeof g_track, "%s", track);
    g_written = 0;
    fill(RING);
    // timers 0+1 en cascada: reloj de 32728 Hz para saber por donde va la reproduccion
    TIMER_CR(0) = 0; TIMER_CR(1) = 0;
    TIMER_DATA(0) = 0; TIMER_DATA(1) = 0;
    TIMER_CR(1) = TIMER_ENABLE | TIMER_CASCADE;
    TIMER_CR(0) = TIMER_ENABLE | TIMER_DIV_1024;
    g_musCh = soundPlaySample(g_ring, SoundFormat_8Bit, RING, MUS_RATE, g_volMus, 64, true, 0);
}

void music_update(void) {
    if (!g_mus || g_musCh < 0) return;
    u32 played = (u32)((u64)timer_ticks() * MUS_RATE / TICKS_PER_SEC);
    // mantener el buffer lleno hasta 2/3 por delante de la posicion de reproduccion
    fill(played + RING * 2 / 3);
}
