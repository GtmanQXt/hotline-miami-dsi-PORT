// Audio: efectos PCM 8 bits en RAM y musica en streaming desde NitroFS.
#pragma once
enum { SND_PUNCH, SND_SWING, SND_HIT, SND_M16, SND_SHOTGUN, SND_DBARREL, SND_SILENCER, SND_EM16,
       SND_DOORHIT, SND_DOOROPEN, SND_PICKUP, SND_THROW, SND_CUT, SND_COMPLETE, SND_MENUUP,
       SND_MENUACCEPT, SND_WEAPONHIT, SND_GLASS, SND_HITWALL,
       SND_UZI, SND_MAGNUM, SND_SCORPION, SND_MP5, SND_COUNT };
void audio_init(void);
void sfx_play(int id);
void music_play(const char *track);  // NULL o "" detiene la musica
void music_update(void);
void audio_set_volume(int mus, int sfx);  // 0..10 cada uno             // llamar una vez por frame
