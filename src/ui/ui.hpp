#pragma once
#include "core/contract.hpp"

bool loadAssets();
void unloadAssets();
void drawHUD(const World&);
void playSfx(int id);

// Musique de fond, en streaming. A appeler a chaque frame : fondu enchaine vers `track`,
// volume = settings().musicVolume (applique en direct).
enum MusicTrack { MUSIC_NONE, MUSIC_MENU, MUSIC_GAME, MUSIC_COUNT };
void updateMusic(int track, float dt);
