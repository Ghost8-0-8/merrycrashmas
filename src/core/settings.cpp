#include "core/settings.hpp"
#include "level/level.hpp"
#include "raylib.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
constexpr const char* kFile = "settings.cfg";
Settings current;
bool readOnly = false;

float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }

constexpr float kMaxBestTime = 5999.f;   // 99:59 : au-dela, valeur absurde (fichier modifie a la main)

// Niveau d'une cle de record ("best12" -> 12) ; -1 si la suite n'est pas un numero valide (ex. "bestCombo")
int savedIndex(const char* key, const char* prefix)
{
    size_t n = std::strlen(prefix);
    if (std::strncmp(key, prefix, n) || !key[n]) return -1;
    int i = 0;
    for (const char* p = key + n; *p; ++p) {
        if (*p < '0' || *p > '9') return -1;
        i = i * 10 + (*p - '0');
        if (i >= Settings::kMaxSavedLevels) return -1;
    }
    return i;
}
}

Settings& settings() { return current; }

void loadSettings()
{
    FILE* f = std::fopen(kFile, "r");
    if (!f) return;   // premier lancement : valeurs par defaut
    char line[128], key[64];
    float v;
    // Format : une ligne "cle valeur" par parametre ; cles inconnues, lignes illisibles et valeurs
    // non finies (nan, inf) ignorees, sans perdre les lignes suivantes
    while (std::fgets(line, sizeof line, f)) {
        if (std::sscanf(line, "%63s %f", key, &v) != 2 || !std::isfinite(v)) continue;
        Settings& s = current;
        const int best = savedIndex(key, "best"), stars = savedIndex(key, "stars"), bonus = savedIndex(key, "bonus");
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
        else if (!std::strcmp(key, "lighting")) s.lighting = v != 0;
        else if (!std::strcmp(key, "showGhost")) s.showGhost = v != 0;
        else if (!std::strcmp(key, "maxLevelReached")) s.maxLevelReached = (int)clampf(v, 0.f, 1000.f);
        else if (best >= 0) s.bestTime[best] = clampf(v, 0.f, kMaxBestTime);
        else if (stars >= 0) s.stars[stars] = (int)clampf(v, 0.f, 3.f);
        else if (bonus >= 0) s.bonus[bonus] = v != 0;
    }
    std::fclose(f);
}

void setSettingsReadOnly(bool ro) { readOnly = ro; }
bool settingsReadOnly() { return readOnly; }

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
    std::fprintf(f, "lighting %d\n", s.lighting);
    std::fprintf(f, "showGhost %d\n", s.showGhost);
    for (int i = 0; i < Settings::kMaxSavedLevels; ++i)
        if (s.bestTime[i] > 0.f || s.stars[i] > 0) std::fprintf(f, "best%d %.2f\nstars%d %d\n", i, s.bestTime[i], i, s.stars[i]);
    for (int i = 0; i < Settings::kMaxSavedLevels; ++i)
        if (s.bonus[i]) std::fprintf(f, "bonus%d 1\n", i);
    std::fclose(f);
}

void applySettings()
{
    SetMasterVolume(current.masterVolume);
    if (current.fullscreen != IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE)) ToggleBorderlessWindowed();
    setWorldLighting(current.lighting);
}
