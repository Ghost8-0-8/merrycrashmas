#include "ui/ui.hpp"
#include "raylib.h"
#include "core/settings.hpp"

namespace {
// --- Musique ---
constexpr float kMusicFade = 1.f;   // secondes pour un fondu entrant ou sortant
const char* const kMusicPaths[MUSIC_COUNT] = { nullptr, "assets/music/menu.ogg", "assets/music/ost1.ogg" };
Music music[MUSIC_COUNT]{};
bool musicOk[MUSIC_COUNT]{};
float musicGain[MUSIC_COUNT]{};      // 0 a 1, suit le fondu
}

bool loadAssets()
{
    bool ok = true;
    for (int i = 1; i < MUSIC_COUNT; ++i) {
        music[i] = LoadMusicStream(kMusicPaths[i]);
        musicOk[i] = IsMusicValid(music[i]);
        if (!musicOk[i]) {
            TraceLog(LOG_WARNING, "MUSIC: %s introuvable, pas de musique", kMusicPaths[i]);
            ok = false;
            continue;
        }
        music[i].looping = true;
    }
    return ok;
}

void unloadAssets()
{
    for (int i = 1; i < MUSIC_COUNT; ++i) {
        if (musicOk[i]) UnloadMusicStream(music[i]);
        musicOk[i] = false;
    }
}

void updateMusic(int track, float dt)
{
    float step = dt / kMusicFade;
    for (int i = 1; i < MUSIC_COUNT; ++i) {
        if (!musicOk[i]) continue;
        bool wanted = i == track;
        if (wanted && !IsMusicStreamPlaying(music[i])) {
            SeekMusicStream(music[i], 0.f);   // chaque morceau repart du debut
            PlayMusicStream(music[i]);
        }
        musicGain[i] += wanted ? step : -step;
        if (musicGain[i] > 1.f) musicGain[i] = 1.f;
        if (musicGain[i] <= 0.f) {
            musicGain[i] = 0.f;
            if (!wanted && IsMusicStreamPlaying(music[i])) StopMusicStream(music[i]);
            continue;
        }
        SetMusicVolume(music[i], musicGain[i] * settings().musicVolume);
        UpdateMusicStream(music[i]);
    }
}

void drawHUD(const World& w)
{
    DrawText(TextFormat("Temps : %.0f", w.timeLeft), 10, 10, 20, RAYWHITE);
    DrawText(TextFormat("Stabilite : %.0f%%", w.stability * 100.f), 10, 34, 20, RAYWHITE);
}

void playSfx(int) {}
