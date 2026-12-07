#include "ui/ui.hpp"
#include "raylib.h"
#include "core/settings.hpp"
#include <cmath>
#include <vector>

namespace {
// --- Musique ---
constexpr float kMusicFade = 1.f;   // secondes pour un fondu entrant ou sortant
const char* const kMusicPaths[MUSIC_COUNT] = { nullptr, "assets/music/menu.ogg", "assets/music/ost1.ogg" };
Music music[MUSIC_COUNT]{};
bool musicOk[MUSIC_COUNT]{};
float musicGain[MUSIC_COUNT]{};      // 0 a 1, suit le fondu

// --- Sons ---
// Les effets sont enregistres bien plus bas que la musique (voix robot : -33 dB de moyenne
// contre -14 dB) : on les normalise au chargement et on baisse la musique pendant qu'ils jouent.
constexpr float kSfxPeak = 0.89f;     // pic vise apres normalisation (-1 dB)
constexpr float kSfxMaxGain = 6.f;    // amplification maximale (+15,5 dB)
constexpr float kSilence = 0.01f;     // sous ce niveau (-40 dB) au debut / a la fin : silence coupe
constexpr float kSilenceKeep = 0.01f; // secondes gardees avant l'attaque (ne pas la couper)
constexpr float kMusicDuck = 0.3f;    // volume de la musique pendant un effet
// Voix robot : compression douce en plus (tanh), pour monter son volume moyen sans saturer
// (x3 : -33 dB -> -14 dB de moyenne, le niveau de la musique)
constexpr float kVoiceDrive = 3.f;
constexpr float kVoiceDuck = 0.2f;    // musique encore plus basse pendant la voix
float duckLevel = kMusicDuck;         // niveau de la baisse en cours
constexpr float kDuckFade = 0.25f;    // secondes pour baisser / remonter la musique
float duckTime = 0.f;                 // secondes d'effet restant a jouer
float duckGain = 1.f;                 // multiplicateur courant de la musique

// Charge un son en l'amplifiant jusqu'a kSfxPeak (sans saturer) ; duree en secondes dans `seconds`.
// drive > 1 : compression douce en plus (le volume moyen monte, les pics restent sous 1)
Sound loadNormalized(const char* path, float& seconds, float drive = 1.f)
{
    Wave wave = LoadWave(path);
    if (!IsWaveValid(wave)) return Sound{};
    WaveFormat(&wave, wave.sampleRate, 32, wave.channels);   // echantillons float

    // Coupe le silence au debut et a la fin : le son part des que la fonction est appelee
    {
        const float* d = (const float*)wave.data;
        auto loud = [&](unsigned int f) {
            for (unsigned int c = 0; c < wave.channels; ++c) {
                float v = d[f * wave.channels + c];
                if (v > kSilence || v < -kSilence) return true;
            }
            return false;
        };
        unsigned int first = 0, last = wave.frameCount;
        while (first < last && !loud(first)) ++first;
        while (last > first && !loud(last - 1)) --last;
        unsigned int keep = (unsigned int)(kSilenceKeep * wave.sampleRate);
        first = first > keep ? first - keep : 0;
        if (last > first && (first > 0 || last < wave.frameCount)) {
            TraceLog(LOG_INFO, "SFX: %s : %.2f s de silence coupees au debut, %.2f s a la fin", path,
                     (float)first / wave.sampleRate, (float)(wave.frameCount - last) / wave.sampleRate);
            WaveCrop(&wave, first, last);
        }
    }

    float* data = (float*)wave.data;
    unsigned int n = wave.frameCount * wave.channels;
    float peak = 0.f;
    for (unsigned int i = 0; i < n; ++i) peak = data[i] > peak ? data[i] : (-data[i] > peak ? -data[i] : peak);
    float gain = peak > 0.f ? kSfxPeak / peak : 1.f;
    if (gain > kSfxMaxGain) gain = kSfxMaxGain;
    for (unsigned int i = 0; i < n; ++i) data[i] *= gain;
    if (drive > 1.f)
        for (unsigned int i = 0; i < n; ++i) data[i] = std::tanh(data[i] * drive);
    seconds = (float)wave.frameCount / wave.sampleRate;
    Sound sound = LoadSoundFromWave(wave);
    UnloadWave(wave);
    TraceLog(LOG_INFO, "SFX: %s normalise (x%.1f, compression x%.1f)", path, gain, drive);
    return sound;
}

// La musique baisse a `level` pendant `seconds` (le plus long des effets en cours, le plus bas niveau)
void duck(float seconds, float level = kMusicDuck)
{
    if (duckTime <= 0.f || level < duckLevel) duckLevel = level;
    if (seconds > duckTime) duckTime = seconds;
}

// Sons du contrat (playSfx) : nullptr = pas encore de fichier, l'appel ne fait rien
const char* const kSfxPaths[SFX_COUNT] = {
    nullptr,                          // SFX_JUMP
    "assets/sfx/collectgift.ogg",     // SFX_PICKUP : le lutin ramasse un cadeau
    "assets/sfx/sendgift.ogg",        // SFX_DELIVER : le cadeau part dans la cheminee
    nullptr,                          // SFX_GLITCH (les glitchs jouent leur propre son)
    nullptr,                          // SFX_CRASH
    nullptr,                          // SFX_WIN
};
// Baisse la musique pendant ces sons (les tres courts ne la font pas pomper)
const bool kSfxDuck[SFX_COUNT] = { false, false, true, false, false, false };
Sound sfx[SFX_COUNT]{};
bool sfxOk[SFX_COUNT]{};
float sfxSeconds[SFX_COUNT]{};
// Survol de menu : copie du son de ramassage (son propre pitch, ne coupe pas le clic)
constexpr float kHoverPitch = 1.5f;
constexpr float kHoverVolume = 0.35f;
Sound hoverSound{};
bool hoverOk = false;

// --- Pas du lutin ---
// footstep.ogg est une suite de pas (~0,55 s d'ecart) tres faible (-52 dB) : on la decoupe en pas
// separes a chaque attaque, et chaque pas est normalise. Le lutin joue un pas par appui de pied.
const char* const kFootstepPath = "assets/sfx/footstep.ogg";
constexpr int kMaxSteps = 16;
constexpr float kStepWindow = 0.01f;     // s : fenetre d'analyse
constexpr float kStepOnset = 0.25f;      // attaque = energie au-dessus de 25 % du plus fort
constexpr float kStepMinGap = 0.2f;      // s minimum entre deux attaques
constexpr float kStepMaxLength = 0.35f;  // s gardees par pas
constexpr float kStepPeak = kSfxPeak;    // pic vise par pas (-1 dB)
constexpr float kStepDrive = 2.f;        // compression douce : un pas est bref, il paraissait trop faible
constexpr float kStepVolume = 1.f;
constexpr float kStepPitchJitter = 0.08f;
Sound steps[kMaxSteps]{};
int stepCount = 0;
int lastStep = -1;

// Decoupe une suite de pas en sons separes, un par attaque
void loadFootsteps(const char* path)
{
    Wave wave = LoadWave(path);
    if (!IsWaveValid(wave)) { TraceLog(LOG_WARNING, "SFX: %s introuvable, pas de bruit de pas", path); return; }
    WaveFormat(&wave, wave.sampleRate, 32, wave.channels);
    const float* d = (const float*)wave.data;
    const unsigned int win = (unsigned int)(kStepWindow * wave.sampleRate), ch = wave.channels;
    const unsigned int windows = wave.frameCount / win;
    std::vector<float> energy(windows, 0.f);
    float maxE = 0.f;
    for (unsigned int w = 0; w < windows; ++w) {
        float e = 0.f;
        for (unsigned int f = w * win; f < (w + 1) * win; ++f)
            for (unsigned int c = 0; c < ch; ++c) e += d[f * ch + c] * d[f * ch + c];
        energy[w] = e;
        if (e > maxE) maxE = e;
    }
    // Attaques : l'energie franchit le seuil, au moins kStepMinGap apres la precedente
    std::vector<unsigned int> onsets;
    const unsigned int gap = (unsigned int)(kStepMinGap / kStepWindow);
    for (unsigned int w = 1; w < windows && onsets.size() < kMaxSteps; ++w)
        if (energy[w] >= maxE * kStepOnset && energy[w - 1] < maxE * kStepOnset
            && (onsets.empty() || w - onsets.back() >= gap))
            onsets.push_back(w);
    for (unsigned int i = 0; i < onsets.size(); ++i) {
        unsigned int first = onsets[i] > 0 ? (onsets[i] - 1) * win : 0;   // 10 ms avant l'attaque
        unsigned int last = first + (unsigned int)(kStepMaxLength * wave.sampleRate);
        if (i + 1 < onsets.size() && last > (onsets[i + 1] - 1) * win) last = (onsets[i + 1] - 1) * win;
        if (last > wave.frameCount) last = wave.frameCount;
        if (last <= first) continue;
        Wave step = WaveCopy(wave);
        WaveCrop(&step, first, last);
        float* s = (float*)step.data;
        unsigned int n = step.frameCount * ch;
        float peak = 0.f;
        for (unsigned int k = 0; k < n; ++k) peak = s[k] > peak ? s[k] : (-s[k] > peak ? -s[k] : peak);
        float gain = peak > 0.f ? kStepPeak / peak : 1.f;
        for (unsigned int k = 0; k < n; ++k) s[k] = std::tanh(s[k] * gain * kStepDrive);
        // Petit fondu de sortie : pas de clic en fin de decoupe
        unsigned int fade = step.frameCount / 5;
        for (unsigned int f = step.frameCount - fade; f < step.frameCount; ++f)
            for (unsigned int c = 0; c < ch; ++c) s[f * ch + c] *= (float)(step.frameCount - f) / fade;
        steps[stepCount++] = LoadSoundFromWave(step);
        UnloadWave(step);
    }
    UnloadWave(wave);
    TraceLog(LOG_INFO, "SFX: %s decoupe en %d pas", path, stepCount);
}

const char* const kLevelUpPath = "assets/sfx/robot/bugadded.ogg";
float levelUpSeconds = 0.f;
Sound levelUp{};
bool levelUpOk = false;

const char* const kGlitchSfxPaths[GLITCH_SFX_COUNT] = {
    "assets/sfx/glitch1.wav", "assets/sfx/glitch2.wav", "assets/sfx/glitch3.wav",
    "assets/sfx/glitch4.wav", "assets/sfx/glitch5.wav", "assets/sfx/ekkoult.ogg",
};
constexpr int kGlitchVoices = 3;     // copies par son : un nouveau son ne coupe pas le precedent
Sound glitchSfx[GLITCH_SFX_COUNT][kGlitchVoices]{};
float glitchSeconds[GLITCH_SFX_COUNT]{};
bool glitchSfxOk[GLITCH_SFX_COUNT]{};
int glitchNext[GLITCH_SFX_COUNT]{};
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
    for (int i = 0; i < GLITCH_SFX_COUNT; ++i) {
        glitchSfx[i][0] = loadNormalized(kGlitchSfxPaths[i], glitchSeconds[i]);
        glitchSfxOk[i] = IsSoundValid(glitchSfx[i][0]);
        if (!glitchSfxOk[i]) {
            TraceLog(LOG_WARNING, "SFX: %s introuvable, pas de son", kGlitchSfxPaths[i]);
            ok = false;
            continue;
        }
        for (int v = 1; v < kGlitchVoices; ++v) glitchSfx[i][v] = LoadSoundAlias(glitchSfx[i][0]);
    }
    for (int i = 0; i < SFX_COUNT; ++i) {
        if (!kSfxPaths[i]) continue;
        sfx[i] = loadNormalized(kSfxPaths[i], sfxSeconds[i]);
        sfxOk[i] = IsSoundValid(sfx[i]);
        if (!sfxOk[i]) {
            TraceLog(LOG_WARNING, "SFX: %s introuvable, pas de son", kSfxPaths[i]);
            ok = false;
        }
    }
    if (sfxOk[SFX_PICKUP]) {
        hoverSound = LoadSoundAlias(sfx[SFX_PICKUP]);
        hoverOk = true;
    }
    loadFootsteps(kFootstepPath);
    levelUp = loadNormalized(kLevelUpPath, levelUpSeconds, kVoiceDrive);
    levelUpOk = IsSoundValid(levelUp);
    if (!levelUpOk) {
        TraceLog(LOG_WARNING, "SFX: %s introuvable, pas de son", kLevelUpPath);
        ok = false;
    }
    return ok;
}

void unloadAssets()
{
    for (int i = 1; i < MUSIC_COUNT; ++i) {
        if (musicOk[i]) UnloadMusicStream(music[i]);
        musicOk[i] = false;
    }
    if (levelUpOk) UnloadSound(levelUp);
    levelUpOk = false;
    for (int i = 0; i < stepCount; ++i) UnloadSound(steps[i]);
    stepCount = 0;
    if (hoverOk) UnloadSoundAlias(hoverSound);   // avant le son d'origine
    hoverOk = false;
    for (int i = 0; i < SFX_COUNT; ++i) {
        if (sfxOk[i]) UnloadSound(sfx[i]);
        sfxOk[i] = false;
    }
    for (int i = 0; i < GLITCH_SFX_COUNT; ++i) {
        if (!glitchSfxOk[i]) continue;
        for (int v = 1; v < kGlitchVoices; ++v) UnloadSoundAlias(glitchSfx[i][v]);
        UnloadSound(glitchSfx[i][0]);
        glitchSfxOk[i] = false;
    }
}

void updateMusic(int track, float dt)
{
    // Musique baissee tant qu'un effet joue, avec un court fondu
    float duckTarget = duckTime > 0.f ? duckLevel : 1.f;
    float duckStep = (1.f - duckLevel) * dt / kDuckFade;
    if (duckGain < duckTarget) duckGain = duckGain + duckStep > duckTarget ? duckTarget : duckGain + duckStep;
    else if (duckGain > duckTarget) duckGain = duckGain - duckStep < duckTarget ? duckTarget : duckGain - duckStep;
    if (duckTime > 0.f) duckTime -= dt;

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
        SetMusicVolume(music[i], musicGain[i] * duckGain * settings().musicVolume);
        UpdateMusicStream(music[i]);
    }
}

void drawHUD(const World& w)
{
    DrawText(TextFormat("Temps : %.0f", w.timeLeft), 10, 10, 20, RAYWHITE);
    DrawText(TextFormat("Stabilite : %.0f%%", w.stability * 100.f), 10, 34, 20, RAYWHITE);
}

void playSfx(int id)
{
    if (id < 0 || id >= SFX_COUNT || !sfxOk[id]) return;
    SetSoundVolume(sfx[id], settings().sfxVolume);
    PlaySound(sfx[id]);
    if (kSfxDuck[id]) duck(sfxSeconds[id]);
    TraceLog(LOG_INFO, "SFX: %s", kSfxPaths[id]);
}

void playMenuClick()
{
    if (!sfxOk[SFX_PICKUP]) return;
    SetSoundVolume(sfx[SFX_PICKUP], settings().sfxVolume);
    PlaySound(sfx[SFX_PICKUP]);
}

void playFootstep(float volume)
{
    if (stepCount == 0) return;
    int i = GetRandomValue(0, stepCount - 1);
    if (stepCount > 1 && i == lastStep) i = (i + 1) % stepCount;   // jamais deux fois le meme pas
    lastStep = i;
    SetSoundPitch(steps[i], 1.f + GetRandomValue(-100, 100) / 100.f * kStepPitchJitter);
    SetSoundVolume(steps[i], settings().sfxVolume * kStepVolume * volume);
    PlaySound(steps[i]);
}

void playMenuHover()
{
    if (!hoverOk) return;
    SetSoundPitch(hoverSound, kHoverPitch);
    SetSoundVolume(hoverSound, settings().sfxVolume * kHoverVolume);
    PlaySound(hoverSound);
}

void playGlitchSfx(int sound, float pitch)
{
    if (sound < 0 || sound >= GLITCH_SFX_COUNT || !glitchSfxOk[sound]) return;
    Sound& s = glitchSfx[sound][glitchNext[sound]];
    glitchNext[sound] = (glitchNext[sound] + 1) % kGlitchVoices;
    SetSoundPitch(s, pitch);
    SetSoundVolume(s, settings().sfxVolume);
    PlaySound(s);
    duck(glitchSeconds[sound] / (pitch > 0.f ? pitch : 1.f));
    TraceLog(LOG_INFO, "SFX: %s (pitch %.1f)", kGlitchSfxPaths[sound], pitch);
}

void playLevelUp()
{
    if (!levelUpOk) return;
    SetSoundVolume(levelUp, settings().sfxVolume);
    PlaySound(levelUp);
    duck(levelUpSeconds, kVoiceDuck);
    TraceLog(LOG_INFO, "SFX: %s", kLevelUpPath);
}
