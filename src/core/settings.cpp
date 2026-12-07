#include "core/settings.hpp"
#include "raylib.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
constexpr const char* kFile = "settings.cfg";
Settings current;
bool readOnly = false;

float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }
}

Settings& settings() { return current; }

void loadSettings()
{
    FILE* f = std::fopen(kFile, "r");
    if (!f) return;   // premier lancement : valeurs par defaut
    char key[64];
    float v;
    // Format : une ligne "cle valeur" par parametre ; les cles inconnues sont ignorees
    while (std::fscanf(f, "%63s %f", key, &v) == 2) {
        Settings& s = current;
        if (!std::strcmp(key, "mouseSensitivity")) s.mouseSensitivity = clampf(v, 0.2f, 3.f);
        else if (!std::strcmp(key, "invertY")) s.invertY = v != 0;
        else if (!std::strcmp(key, "fov")) s.fov = clampf(v, 45.f, 100.f);
        else if (!std::strcmp(key, "masterVolume")) s.masterVolume = clampf(v, 0.f, 1.f);
        else if (!std::strcmp(key, "musicVolume")) s.musicVolume = clampf(v, 0.f, 1.f);
        else if (!std::strcmp(key, "sfxVolume")) s.sfxVolume = clampf(v, 0.f, 1.f);
        else if (!std::strcmp(key, "fullscreen")) s.fullscreen = v != 0;
        else if (!std::strcmp(key, "showFps")) s.showFps = v != 0;
        else if (!std::strcmp(key, "shakeIntensity")) s.shakeIntensity = clampf(v, 0.f, 1.f);
        else if (!std::strcmp(key, "screenFlashes")) s.screenFlashes = v != 0;
        else if (!std::strcmp(key, "maxLevelReached")) s.maxLevelReached = std::max(0, (int)v);
        else if (!std::strncmp(key, "best", 4) && key[4]) {
            int i = std::atoi(key + 4);
            if (i >= 0 && i < Settings::kMaxSavedLevels) s.bestTime[i] = std::max(0.f, v);
        } else if (!std::strncmp(key, "stars", 5) && key[5]) {
            int i = std::atoi(key + 5);
            if (i >= 0 && i < Settings::kMaxSavedLevels) s.stars[i] = std::clamp((int)v, 0, 3);
        }
    }
    std::fclose(f);
}

void setSettingsReadOnly(bool ro) { readOnly = ro; }

void saveSettings()
{
    if (readOnly) return;
    FILE* f = std::fopen(kFile, "w");
    if (!f) {
        TraceLog(LOG_WARNING, "Impossible d'ecrire %s", kFile);
        return;
    }
    const Settings& s = current;
    std::fprintf(f, "mouseSensitivity %.2f\ninvertY %d\nfov %.0f\n", s.mouseSensitivity, s.invertY, s.fov);
    std::fprintf(f, "masterVolume %.2f\nmusicVolume %.2f\nsfxVolume %.2f\n", s.masterVolume, s.musicVolume, s.sfxVolume);
    std::fprintf(f, "fullscreen %d\nshowFps %d\nmaxLevelReached %d\n", s.fullscreen, s.showFps, s.maxLevelReached);
    std::fprintf(f, "shakeIntensity %.2f\nscreenFlashes %d\n", s.shakeIntensity, s.screenFlashes);
    for (int i = 0; i < Settings::kMaxSavedLevels; ++i)
        if (s.bestTime[i] > 0.f || s.stars[i] > 0) std::fprintf(f, "best%d %.2f\nstars%d %d\n", i, s.bestTime[i], i, s.stars[i]);
    std::fclose(f);
}

void applySettings()
{
    SetMasterVolume(current.masterVolume);
    if (current.fullscreen != IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE)) ToggleBorderlessWindowed();
}
