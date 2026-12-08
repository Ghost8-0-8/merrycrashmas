#include "ui/ui.hpp"
#include "raylib.h"
#include "core/settings.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
// --- Musique ---
constexpr float kMusicFade = 1.f;   // secondes pour un fondu entrant ou sortant
const char* const kMusicPaths[MUSIC_COUNT] = { nullptr, "assets/music/menu.ogg", "assets/music/ost1.ogg",
                                               "assets/music/boss.ogg", "assets/music/epicboss.ogg",
                                               "assets/music/victory.ogg" };
// Volume propre a chaque morceau (boss.ogg est mixe plus bas que les autres)
const float kMusicTrackGain[MUSIC_COUNT] = { 0.f, 1.f, 1.f, 1.45f, 1.9f, 1.f };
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
// Rembobinage de la musique (musicRewind)
constexpr float kRewindScrub = 0.5f;     // s : la bande recule par petits bouts aigus
constexpr float kRewindRecover = 0.4f;   // s : elle repart, de plus en plus vite
constexpr float kRewindChunk = 0.05f;    // s entre deux sauts en arriere (bruit de bande)
constexpr float kRewindPitch = 1.9f;     // hauteur pendant le rembobinage
constexpr float kRewindSlow = 0.45f;     // hauteur au moment ou la bande repart
float rewindT = -1.f;                    // < 0 : pas de rembobinage en cours
float rewindFrom = 0.f, rewindBack = 0.f, rewindChunk = 0.f;
int currentTrack = 0;
bool musicPaused = false;   // menu pause : flux suspendus (setMusicPaused)
// Musique du boss qui glitche (glitch5.wav par-dessus, la musique bégaie un instant)
constexpr float kMusicGlitchMin = 5.f, kMusicGlitchMax = 11.f;   // s entre deux glitchs
constexpr float kStutterTime = 0.32f;    // s de begaiement
constexpr float kStutterLoop = 0.075f;   // s : le meme bout de musique repete
constexpr float kMusicGlitchVolume = 0.6f;
float musicGlitchIn = 6.f;
float stutterT = -1.f, stutterPos = 0.f, stutterLoop = 0.f;
// Son de cassette rembobinee (genere), joue par musicRewind
constexpr int kRewindRate = 44100;
constexpr float kRewindLength = 0.62f;
constexpr float kRewindSfxVolume = 0.7f;
constexpr float kTeleportVolume = 0.55f;   // ekkoult.ogg
Sound rewindSfx{};
bool rewindSfxOk = false;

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
    "assets/sfx/jump.ogg",            // SFX_JUMP : s'il manque, son de saut genere (makeJumpWave)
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

// --- Saut genere (pas de fichier de saut) : "boing" qui monte, souffle d'elan, grelot du bonnet ---
constexpr int kJumpRate = 44100;
constexpr float kJumpLength = 0.32f;       // s
constexpr float kJumpSweep = 0.16f;        // s du "boing"
constexpr float kJumpFreqLow = 280.f, kJumpFreqHigh = 650.f;   // Hz
constexpr float kJumpBell = 2350.f;        // Hz du grelot
constexpr float kJumpPitchJitter = 0.06f;
constexpr float kJumpVolume = 0.7f;        // un peu en retrait : on saute souvent
bool jumpGenerated = false;

// --- Porte : sons generes ---
const char* const kDoorPaths[DOOR_SFX_COUNT] = { "assets/sfx/door_open.ogg", "assets/sfx/door_close.ogg", nullptr };
constexpr float kDoorVolume = 0.8f;
Sound doorSfx[DOOR_SFX_COUNT]{};
bool doorOk[DOOR_SFX_COUNT]{};
bool doorCloseFromFile = false;   // fichier de fermeture fourni : pas de claquement genere en plus

// Remplit une onde mono 44,1 kHz avec f(t), normalisee a kSfxPeak, fondu de sortie
template <typename F>
Wave synthWave(float seconds, F f)
{
    const int n = (int)(seconds * kJumpRate);
    float* data = (float*)MemAlloc(n * sizeof(float));
    float peak = 0.f;
    for (int i = 0; i < n; ++i) {
        data[i] = f((float)i / kJumpRate);
        peak = std::fmax(peak, std::fabs(data[i]));
    }
    for (int i = n - n / 10; i < n; ++i) data[i] *= (float)(n - i) / (n / 10);
    if (peak > 0.f) for (int i = 0; i < n; ++i) data[i] *= kSfxPeak / peak;
    Wave w{};
    w.frameCount = (unsigned int)n;
    w.sampleRate = kJumpRate;
    w.sampleSize = 32;
    w.channels = 1;
    w.data = data;
    return w;
}

// Grincement de gond : train d'impulsions dont la cadence ondule (bois qui frotte), filtre
struct Creak {
    float phase = 0.f, lp = 0.f, base, depth, rate;
    Creak(float b, float d, float r) : base(b), depth(d), rate(r) {}
    float operator()(float t, float len)
    {
        float f = base + depth * std::sin(t * rate) + depth * 0.5f * std::sin(t * rate * 2.7f + 1.f);
        phase += f / kJumpRate;
        float pulse = std::exp(-(phase - std::floor(phase)) * 9.f);   // petit "tic" par periode
        lp += (pulse - lp) * 0.35f;
        float env = std::fmin(1.f, t / 0.04f) * std::fmin(1.f, (len - t) / 0.12f);
        return (pulse - lp) * env;
    }
};

Wave makeDoorOpenWave()
{
    Creak creak(55.f, 25.f, 7.f);
    unsigned int seed = 777u;
    return synthWave(0.75f, [&](float t) {
        // Declic de la poignee au debut, puis grincement
        seed = seed * 1664525u + 1013904223u;
        float click = t < 0.03f ? (((seed >> 9) & 0xFFFF) / 32768.f - 1.f) * std::exp(-t / 0.006f) : 0.f;
        float ct = t - 0.05f;
        return click * 0.8f + (ct > 0.f ? creak(ct, 0.7f) * 0.7f : 0.f);
    });
}

Wave makeDoorCloseWave()
{
    Creak creak(70.f, 20.f, 9.f);
    return synthWave(0.45f, [&](float t) { return creak(t, 0.45f) * 0.6f; });
}

Wave makeDoorShutWave()
{
    unsigned int seed = 4242u;
    float lp = 0.f;
    return synthWave(0.3f, [&](float t) {
        // Claquement : coup sourd grave + bruit de bois filtre
        seed = seed * 1664525u + 1013904223u;
        float white = ((seed >> 9) & 0xFFFF) / 32768.f - 1.f;
        lp += (white - lp) * 0.12f;
        float thump = std::sin(2.f * PI * (95.f - 40.f * t) * t) * std::exp(-t / 0.07f);
        return thump + lp * 2.5f * std::exp(-t / 0.03f);
    });
}

// --- Pas dans la neige : crissement = nuee de petits craquements + souffle feutre ---
constexpr int kSnowStepVariants = 5;
constexpr float kSnowStepVolume = 0.9f;
Sound snowSteps[kSnowStepVariants]{};
bool snowStepsOk = false;
int lastSnowStep = -1;

Wave makeSnowStepWave(int variant)
{
    unsigned int seed = 9001u + variant * 7919u;
    auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return ((seed >> 9) & 0xFFFF) / 65535.f; };
    // Instants des craquements, groupes dans le premier dixieme de seconde
    float clicks[40];
    for (float& c : clicks) c = 0.01f + 0.13f * rnd() * rnd();
    float lp = 0.f, lp2 = 0.f;
    unsigned int nseed = 1234u + variant;
    return synthWave(0.24f, [&](float t) {
        nseed = nseed * 1664525u + 1013904223u;
        float white = ((nseed >> 9) & 0xFFFF) / 32768.f - 1.f;
        lp += (white - lp) * 0.3f;            // souffle feutre (compression de la neige)
        lp2 += (white - lp2) * 0.85f;         // grain aigu des craquements
        float body = lp * std::exp(-t / 0.06f) * std::fmin(1.f, t / 0.008f) * 0.8f;
        float crack = 0.f;
        for (float c : clicks) {
            float d = t - c;
            if (d >= 0.f && d < 0.006f) crack += std::exp(-d / 0.0015f);
        }
        return body + lp2 * crack * 0.35f;
    });
}

// Cassette rembobinee : moteur qui siffle en montant, bande qui crepite par petits bouts, puis "clac" a l'arret
Wave makeRewindWave()
{
    const int n = (int)(kRewindLength * kRewindRate);
    float* data = (float*)MemAlloc(n * sizeof(float));
    float phase = 0.f, phase2 = 0.f, noise = 0.f, band = 0.f;
    unsigned int seed = 777u;
    const float scrub = 0.5f;
    for (int i = 0; i < n; ++i) {
        float t = (float)i / kRewindRate;
        seed = seed * 1664525u + 1013904223u;
        float white = ((seed >> 9) & 0xFFFF) / 32768.f - 1.f;
        float out = 0.f;
        if (t < scrub) {
            float k = t / scrub;
            // Sifflement du moteur qui accelere, avec du pleurage
            float freq = 420.f + 1300.f * k * k + 40.f * std::sin(2.f * PI * 9.f * t);
            phase += 2.f * PI * freq / kRewindRate;
            phase2 += 2.f * PI * freq * 2.01f / kRewindRate;
            float whir = std::sin(phase) * 0.5f + std::sin(phase2) * 0.2f;
            // Bande qui crepite : bruit filtre hache en petits bouts (comme la musique qui recule)
            noise += (white - noise) * 0.35f;
            band += (noise - band) * 0.5f;
            float chop = std::fmod(t, 0.05f) < 0.035f ? 1.f : 0.25f;
            float env = std::fmin(1.f, t / 0.02f) * (0.6f + 0.4f * k);
            out = (whir * 0.55f + (noise - band) * 1.4f * chop) * env;
        }
        // Arret de la bande : petit "clac" grave
        float ct = t - scrub;
        if (ct >= 0.f) out += (std::sin(2.f * PI * 95.f * ct) * 0.9f + white * 0.4f) * std::exp(-ct / 0.025f);
        data[i] = out;
    }
    for (int i = n - n / 8; i < n; ++i) data[i] *= (float)(n - i) / (n / 8);
    float peak = 0.f;
    for (int i = 0; i < n; ++i) peak = std::fmax(peak, std::fabs(data[i]));
    if (peak > 0.f) for (int i = 0; i < n; ++i) data[i] *= kSfxPeak / peak;
    Wave w{};
    w.frameCount = (unsigned int)n;
    w.sampleRate = kRewindRate;
    w.sampleSize = 32;
    w.channels = 1;
    w.data = data;
    return w;
}

Wave makeJumpWave()
{
    const int n = (int)(kJumpLength * kJumpRate);
    float* data = (float*)MemAlloc(n * sizeof(float));
    float phase = 0.f, noise = 0.f;
    unsigned int seed = 12345u;
    for (int i = 0; i < n; ++i) {
        float t = (float)i / kJumpRate;
        // Boing : sinus dont la frequence monte vite puis se stabilise, attaque 5 ms, decroissance
        float k = t < kJumpSweep ? t / kJumpSweep : 1.f;
        float freq = kJumpFreqLow + (kJumpFreqHigh - kJumpFreqLow) * (1.f - (1.f - k) * (1.f - k));
        phase += 2.f * PI * freq / kJumpRate;
        float env = std::fmin(1.f, t / 0.005f) * std::exp(-t / 0.07f);
        float boing = (std::sin(phase) + 0.3f * std::sin(2.f * phase)) * env;
        // Souffle d'elan : bruit filtre, tres court
        seed = seed * 1664525u + 1013904223u;
        float white = ((seed >> 9) & 0xFFFF) / 32768.f - 1.f;
        noise += (white - noise) * 0.25f;
        float whoosh = noise * std::exp(-t / 0.03f) * 0.5f;
        // Grelot : deux partiels inharmoniques qui sonnent un peu plus longtemps
        float bt = t - 0.02f;
        float bell = bt > 0.f ? (std::sin(2.f * PI * kJumpBell * bt) + 0.5f * std::sin(2.f * PI * kJumpBell * 2.76f * bt))
                                * std::exp(-bt / 0.09f) * 0.22f : 0.f;
        data[i] = boing * 0.7f + whoosh + bell;
    }
    // Fondu de sortie, puis normalisation (les trois couches additionnees peuvent depasser 1)
    for (int i = n - n / 10; i < n; ++i) data[i] *= (float)(n - i) / (n / 10);
    float peak = 0.f;
    for (int i = 0; i < n; ++i) peak = std::fmax(peak, std::fabs(data[i]));
    if (peak > 0.f) for (int i = 0; i < n; ++i) data[i] *= kSfxPeak / peak;
    Wave w{};
    w.frameCount = (unsigned int)n;
    w.sampleRate = kJumpRate;
    w.sampleSize = 32;
    w.channels = 1;
    w.data = data;
    return w;
}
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
const char* const kVoicePaths[VOICE_COUNT] = {
    "assets/sfx/robot/lastlevel.ogg", "assets/sfx/robot/merrychristmasCorro.ogg", "assets/sfx/robot/redemarrage.ogg",
};
float voiceSeconds[VOICE_COUNT]{};
Sound voices[VOICE_COUNT]{};
bool voiceOk[VOICE_COUNT]{};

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
    {
        Wave w = makeRewindWave();
        rewindSfx = LoadSoundFromWave(w);
        UnloadWave(w);
        rewindSfxOk = IsSoundValid(rewindSfx);
    }
    for (int i = 0; i < SFX_COUNT; ++i) {
        if (!kSfxPaths[i]) continue;
        if (i == SFX_JUMP && !FileExists(kSfxPaths[i])) {   // pas de fichier : son de saut genere
            Wave w = makeJumpWave();
            sfxSeconds[i] = kJumpLength;
            sfx[i] = LoadSoundFromWave(w);
            UnloadWave(w);
            sfxOk[i] = IsSoundValid(sfx[i]);
            jumpGenerated = true;
            TraceLog(LOG_INFO, "SFX: saut genere (pas de %s)", kSfxPaths[i]);
            continue;
        }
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
    for (int i = 0; i < kSnowStepVariants; ++i) {
        Wave w = makeSnowStepWave(i);
        snowSteps[i] = LoadSoundFromWave(w);
        UnloadWave(w);
    }
    snowStepsOk = IsSoundValid(snowSteps[0]);
    for (int i = 0; i < DOOR_SFX_COUNT; ++i) {
        if (kDoorPaths[i] && FileExists(kDoorPaths[i])) {
            float sec = 0.f;
            doorSfx[i] = loadNormalized(kDoorPaths[i], sec);
            if (i == DOOR_SFX_CLOSE) doorCloseFromFile = true;
        } else {
            Wave w = i == DOOR_SFX_OPEN ? makeDoorOpenWave() : i == DOOR_SFX_CLOSE ? makeDoorCloseWave() : makeDoorShutWave();
            doorSfx[i] = LoadSoundFromWave(w);
            UnloadWave(w);
        }
        doorOk[i] = IsSoundValid(doorSfx[i]);
    }
    levelUp = loadNormalized(kLevelUpPath, levelUpSeconds, kVoiceDrive);
    levelUpOk = IsSoundValid(levelUp);
    for (int i = 0; i < VOICE_COUNT; ++i) {
        voices[i] = loadNormalized(kVoicePaths[i], voiceSeconds[i], kVoiceDrive);
        voiceOk[i] = IsSoundValid(voices[i]);
        if (!voiceOk[i]) TraceLog(LOG_WARNING, "SFX: %s introuvable, pas de son", kVoicePaths[i]);
    }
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
    if (rewindSfxOk) UnloadSound(rewindSfx);
    rewindSfxOk = false;
    for (int i = 0; i < VOICE_COUNT; ++i) {
        if (voiceOk[i]) UnloadSound(voices[i]);
        voiceOk[i] = false;
    }
    levelUpOk = false;
    for (int i = 0; i < DOOR_SFX_COUNT; ++i) {
        if (doorOk[i]) UnloadSound(doorSfx[i]);
        doorOk[i] = false;
    }
    if (snowStepsOk) for (Sound& s : snowSteps) UnloadSound(s);
    snowStepsOk = false;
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
    if (musicPaused) return;   // menu pause : rien ne bouge (ni fondu, ni glitch, ni rembobinage)
    // Musique baissee tant qu'un effet joue, avec un court fondu
    float duckTarget = duckTime > 0.f ? duckLevel : 1.f;
    float duckStep = (1.f - duckLevel) * dt / kDuckFade;
    if (duckGain < duckTarget) duckGain = duckGain + duckStep > duckTarget ? duckTarget : duckGain + duckStep;
    else if (duckGain > duckTarget) duckGain = duckGain - duckStep < duckTarget ? duckTarget : duckGain - duckStep;
    if (duckTime > 0.f) duckTime -= dt;

    float step = dt / kMusicFade;
    if (track != currentTrack)
        TraceLog(LOG_INFO, "MUSIC: piste %s", track > 0 && track < MUSIC_COUNT ? kMusicPaths[track] : "aucune");
    currentTrack = track;
    if (rewindT >= 0.f) rewindT += dt;
    // Musique du boss : de temps en temps, glitch5.wav et la musique begaie
    if (stutterT >= 0.f) stutterT += dt;
    const bool glitchy = track == MUSIC_BOSS || track == MUSIC_SANTA_EXE;   // finale et SANTA.EXE
    if (glitchy && musicOk[track] && musicGain[track] > 0.5f && rewindT < 0.f) {
        musicGlitchIn -= dt;
        if (musicGlitchIn <= 0.f) {
            musicGlitchIn = kMusicGlitchMin + (kMusicGlitchMax - kMusicGlitchMin) * GetRandomValue(0, 1000) / 1000.f;
            if (glitchSfxOk[GLITCH_SFX_5]) {   // sans baisser la musique : il fait partie du morceau
                Sound& g = glitchSfx[GLITCH_SFX_5][glitchNext[GLITCH_SFX_5]];
                glitchNext[GLITCH_SFX_5] = (glitchNext[GLITCH_SFX_5] + 1) % kGlitchVoices;
                SetSoundPitch(g, 0.85f + GetRandomValue(0, 40) / 100.f);
                SetSoundVolume(g, settings().musicVolume * kMusicGlitchVolume);
                PlaySound(g);
            }
            stutterT = 0.f;
            stutterPos = GetMusicTimePlayed(music[track]);
            stutterLoop = kStutterLoop;
            TraceLog(LOG_INFO, "MUSIC: glitch de la musique du boss");
        }
    } else {
        musicGlitchIn = std::max(musicGlitchIn, 3.f);
    }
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
        float gain = duckGain;
        bool stutter = wanted && (i == MUSIC_BOSS || i == MUSIC_SANTA_EXE) && stutterT >= 0.f && rewindT < 0.f;
        if (stutter && stutterT >= kStutterTime) { stutter = false; stutterT = -1.f; }
        if ((!wanted || rewindT < 0.f) && !stutter) SetMusicPitch(music[i], 1.f);   // effets finis ou coupes
        if (stutter) {   // begaiement : le meme petit bout repete, un peu plus grave
            stutterLoop -= dt;
            if (stutterLoop <= 0.f) {
                SeekMusicStream(music[i], stutterPos);
                stutterLoop = kStutterLoop;
            }
            SetMusicPitch(music[i], 0.8f);
        }
        if (wanted && rewindT >= 0.f) {
            // Cassette rembobinee : on recule par sauts en jouant aigu, puis la bande repart en accelerant
            float len = GetMusicTimeLength(music[i]);
            if (rewindT < kRewindScrub) {
                rewindChunk -= dt;
                if (rewindChunk <= 0.f && len > 0.f) {
                    float k = rewindT / kRewindScrub;
                    float pos = std::fmod(rewindFrom - rewindBack * (1.f - (1.f - k) * (1.f - k)) + len * 4.f, len);
                    SeekMusicStream(music[i], pos);
                    rewindChunk = kRewindChunk;
                }
                SetMusicPitch(music[i], kRewindPitch);
            } else if (rewindT < kRewindScrub + kRewindRecover) {
                float k = (rewindT - kRewindScrub) / kRewindRecover;
                SetMusicPitch(music[i], kRewindSlow + (1.f - kRewindSlow) * k * k);
            } else {
                SetMusicPitch(music[i], 1.f);
                rewindT = -1.f;
            }
            gain = std::max(gain, 0.85f);   // le son du retour en arriere ne l'etouffe pas
        }
        SetMusicVolume(music[i], musicGain[i] * gain * settings().musicVolume * kMusicTrackGain[i]);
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
    SetSoundVolume(sfx[id], settings().sfxVolume * (id == SFX_JUMP ? kJumpVolume : 1.f));
    // Saut : hauteur legerement differente a chaque fois
    SetSoundPitch(sfx[id], id == SFX_JUMP ? 1.f + GetRandomValue(-100, 100) / 100.f * kJumpPitchJitter : 1.f);
    PlaySound(sfx[id]);
    if (kSfxDuck[id]) duck(sfxSeconds[id]);
    TraceLog(LOG_INFO, "SFX: %s", id == SFX_JUMP && jumpGenerated ? "saut genere" : kSfxPaths[id]);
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

void playDoorSfx(int sound)
{
    if (sound < 0 || sound >= DOOR_SFX_COUNT || !doorOk[sound]) return;
    if (sound == DOOR_SFX_SHUT && doorCloseFromFile) return;   // le fichier de fermeture claque deja
    SetSoundVolume(doorSfx[sound], settings().sfxVolume * kDoorVolume);
    SetSoundPitch(doorSfx[sound], 1.f + GetRandomValue(-50, 50) / 1000.f);
    PlaySound(doorSfx[sound]);
    TraceLog(LOG_INFO, "SFX: porte %s", sound == DOOR_SFX_OPEN ? "ouverte" : sound == DOOR_SFX_CLOSE ? "se ferme" : "claque");
}

void playSnowStep(float volume)
{
    if (!snowStepsOk) return;
    int i = GetRandomValue(0, kSnowStepVariants - 1);
    if (i == lastSnowStep) i = (i + 1) % kSnowStepVariants;
    lastSnowStep = i;
    SetSoundPitch(snowSteps[i], 0.9f + GetRandomValue(0, 200) / 1000.f);
    SetSoundVolume(snowSteps[i], settings().sfxVolume * kSnowStepVolume * volume);
    PlaySound(snowSteps[i]);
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
    // ekkoult (teleportation du retour en arriere) un peu moins fort que les glitchs
    SetSoundVolume(s, settings().sfxVolume * (sound == GLITCH_SFX_TELEPORT ? kTeleportVolume : 1.f));
    PlaySound(s);
    duck(glitchSeconds[sound] / (pitch > 0.f ? pitch : 1.f));
    TraceLog(LOG_INFO, "SFX: %s (pitch %.1f)", kGlitchSfxPaths[sound], pitch);
}

void setMusicPaused(bool paused)
{
    if (paused == musicPaused) return;
    musicPaused = paused;
    for (int i = 1; i < MUSIC_COUNT; ++i) {
        if (!musicOk[i] || musicGain[i] <= 0.f) continue;
        if (paused) PauseMusicStream(music[i]);
        else ResumeMusicStream(music[i]);
    }
    TraceLog(LOG_INFO, "MUSIC: %s", paused ? "pause" : "reprise");
}

void musicRewind(float seconds)
{
    if (currentTrack <= 0 || currentTrack >= MUSIC_COUNT || !musicOk[currentTrack]) return;
    if (rewindT < 0.f) rewindFrom = GetMusicTimePlayed(music[currentTrack]);   // deja en cours : on prolonge
    rewindBack = seconds;
    rewindT = 0.f;
    rewindChunk = 0.f;
    if (rewindSfxOk) {
        SetSoundVolume(rewindSfx, settings().sfxVolume * kRewindSfxVolume);
        PlaySound(rewindSfx);
    }
    TraceLog(LOG_INFO, "MUSIC: rembobinage de %.1f s", seconds);
}

void playVoice(int voice)
{
    if (voice < 0 || voice >= VOICE_COUNT || !voiceOk[voice]) return;
    SetSoundVolume(voices[voice], settings().sfxVolume);
    PlaySound(voices[voice]);
    duck(voiceSeconds[voice], kVoiceDuck);
    TraceLog(LOG_INFO, "SFX: %s", kVoicePaths[voice]);
}

void playLevelUp()
{
    if (!levelUpOk) return;
    SetSoundVolume(levelUp, settings().sfxVolume);
    PlaySound(levelUp);
    duck(levelUpSeconds, kVoiceDuck);
    TraceLog(LOG_INFO, "SFX: %s", kLevelUpPath);
}
