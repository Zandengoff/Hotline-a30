// a30_audio.h — SDL2/ALSA output + stb_vorbis music thread for the A30.
// Only built/used with HM_A30_SDL defined (the bench binary has no SDL).
#pragma once
#include <string>

// sndLoad(dataDir) (mixer.cpp:28-34: dataDir/sound.z + dataDir/music/songs.txt),
// SDL_OpenAudio whose callback calls sndMix (tests/hm.cpp:71 pattern), and the
// music decoder thread. Returns false (logged) when the SFX pack is missing;
// music degrades to off when songs.txt/songs are absent.
bool a30AudioStart(const std::string& dataDir);
void a30AudioStop();     // musStop, bounded wait like pspSoundEnd (snd_psp.cpp:67-69), join, close
void a30AudioReport();   // sndStat/music summary line, pspSoundReport pattern (snd_psp.cpp:74)
