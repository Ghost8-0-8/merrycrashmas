#include "core/transition.hpp"
#include "core/settings.hpp"
#include "glitches/screen_glitch.hpp"
#include "ui/ui.hpp"
#include "raylib.h"
#include <algorithm>
#include <cmath>

namespace {
// --- Reglages (s) ---
struct Timing {
    float glitch;                  // gros glitch (flashs actives)
    float fadeOut, hold, fadeIn;   // fondu au noir (flashs coupes) : descente, noir tenu, remontee
    float pitchIn, pitchOut;       // sons du glitch : au depart (l'image decroche), a l'action
};
const Timing kTimings[] = {
    { 0.45f, 0.12f, 0.f, 0.2f, 1.15f, 1.6f },     // Restart : R maintenu, Reessayer, Recommencer
    { 1.f, 0.25f, 0.2f, 0.3f, 0.85f, 1.4f },      // Menu : Rejouer, Menu principal
    { 1.5f, 0.3f, 0.35f, 0.35f, 0.7f, 1.3f },     // Level : niveau suivant, lancement depuis un menu
};
constexpr float kGlitchPeak = 0.49f;   // pic du glitch d'ecran, en fraction de sa duree (kPeakAt de screen_glitch.cpp)
// Carte de titre (fractions de la duree du glitch) : apparait pendant la montee, part pendant la retombee
constexpr float kCardIn0 = 0.1f, kCardIn1 = 0.28f, kCardOut0 = 0.72f, kCardOut1 = 0.92f;
constexpr int kCardH = 150;            // px, bande sombre derriere le texte
constexpr int kBarW = 360, kBarH = 6;  // px, barre de chargement
const Color kTerm = { 120, 255, 170, 255 };    // vert terminal
const Color kCyan = { 40, 255, 255, 255 };
const Color kMagenta = { 255, 40, 120, 255 };

float smooth01(float x)
{
    x = std::clamp(x, 0.f, 1.f);
    return x * x * (3.f - 2.f * x);
}

// Pseudo-aleatoire stable (0..1)
float hash01(int i)
{
    unsigned h = (unsigned)i * 2654435761u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return (h & 0xFFFF) / 65535.f;
}
}   // namespace

bool Transition::start(Speed speed, const std::string& t, const std::string& s)
{
    if (pending) return false;
    const Timing& k = kTimings[(int)speed];
    glitch = settings().screenFlashes;
    time = 0.f;
    if (glitch) {
        duration = k.glitch;
        actAt = kGlitchPeak * k.glitch;
        startScreenGlitch(k.glitch);
        playGlitchSfx(GLITCH_SFX_2, k.pitchIn);   // l'image decroche
    } else {
        fadeOut = std::max(k.fadeOut, 0.01f);
        fadeIn = std::max(k.fadeIn, 0.01f);
        actAt = fadeOut + k.hold;
        duration = actAt + fadeIn;
    }
    pitchOut = k.pitchOut;
    title = t;
    subtitle = s;
    pending = true;
    return true;
}

bool Transition::update(float dt)
{
    if (!pending && time >= duration) return false;
    time += dt;
    if (!pending) return false;
    // Glitch : au pic ; jamais bloque si le glitch d'ecran est coupe ou relance ailleurs (limite de temps)
    bool due = glitch ? screenGlitchPeakReached() || time >= duration || (!screenGlitchActive() && time >= actAt)
                      : time >= actAt;
    if (!due) return false;
    pending = false;
    if (glitch) playGlitchSfx(GLITCH_SFX_4, pitchOut);   // le nouvel ecran se recompose
    return true;
}

void Transition::draw() const
{
    if (!visible()) return;
    const int w = GetScreenWidth(), h = GetScreenHeight();
    float card;   // opacite de la carte de titre
    if (glitch) {
        float p = time / duration;
        card = smooth01((p - kCardIn0) / (kCardIn1 - kCardIn0)) * (1.f - smooth01((p - kCardOut0) / (kCardOut1 - kCardOut0)));
    } else {
        // Fondu au noir : descend, tient le noir (l'action a la fin), puis remonte. La carte suit le noir
        float veil = time < actAt ? smooth01(time / fadeOut) : 1.f - smooth01((time - actAt) / fadeIn);
        DrawRectangle(0, 0, w, h, ColorAlpha(BLACK, veil));
        card = veil;
    }
    if (title.empty() || card < 0.01f) return;

    // Bande sombre, filets cyan et magenta (signal video)
    const int cy = h / 2;
    DrawRectangle(0, cy - kCardH / 2, w, kCardH, ColorAlpha(BLACK, 0.72f * card));
    DrawRectangle(0, cy - kCardH / 2, w, 2, ColorAlpha(kCyan, 0.8f * card));
    DrawRectangle(0, cy + kCardH / 2 - 2, w, 2, ColorAlpha(kMagenta, 0.8f * card));

    // Ligne du haut facon console : "> CHARGEMENT  NIVEAU 3_" (curseur qui clignote, fixe sans flashs)
    const char* top = TextFormat("> %s", title.c_str());
    const int ts = 20, tw = MeasureText(top, ts), tx = (w - tw) / 2, ty = cy - 58;
    DrawText(top, tx, ty, ts, ColorAlpha(kTerm, card));
    if (!glitch || std::fmod(time, 0.4f) < 0.2f) DrawRectangle(tx + tw + 4, ty + ts - 4, 10, 3, ColorAlpha(kTerm, card));

    // Nom en grand : couleurs decalees ; avec les flashs, il se decoupe parfois en bandes qui glissent
    if (!subtitle.empty()) {
        const char* sub = subtitle.c_str();
        int ss = 48;
        while (ss > 20 && MeasureText(sub, ss) > w - 80) ss -= 2;
        const int sx = (w - MeasureText(sub, ss)) / 2, sy = cy - 26 + (48 - ss) / 2;
        DrawText(sub, sx - 3, sy, ss, ColorAlpha(kMagenta, 0.55f * card));
        DrawText(sub, sx + 3, sy, ss, ColorAlpha(kCyan, 0.55f * card));
        const int seed = (int)(time * 14.f);
        if (glitch && hash01(seed) > 0.75f) {
            const int bands = 3, bh = ss / bands + 1;
            for (int i = 0; i < bands; ++i) {
                int dx = (int)((hash01(seed * 7 + i * 13) - 0.5f) * 24.f);
                BeginScissorMode(0, sy + i * bh, w, bh);
                DrawText(sub, sx + dx, sy, ss, ColorAlpha(RAYWHITE, card));
                EndScissorMode();
            }
        } else {
            DrawText(sub, sx, sy, ss, ColorAlpha(RAYWHITE, card));
        }
    }

    // Barre de chargement : pleine a l'action, puis "OK"
    const float prog = pending ? std::min(1.f, time / std::max(actAt, 0.01f)) : 1.f;
    const int bx = (w - kBarW) / 2, by = cy + 40;
    DrawRectangleLines(bx - 2, by - 2, kBarW + 4, kBarH + 4, ColorAlpha(kTerm, 0.6f * card));
    DrawRectangle(bx, by, (int)(kBarW * prog), kBarH, ColorAlpha(pending ? kCyan : kTerm, card));
    DrawText(pending ? TextFormat("%d %%", (int)(prog * 100.f)) : "OK", bx + kBarW + 12, by - 5, 16, ColorAlpha(kTerm, card));
}
