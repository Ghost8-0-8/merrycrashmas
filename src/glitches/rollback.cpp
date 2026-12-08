#include "core/contract.hpp"
#include "ui/ui.hpp"
#include "player/player.hpp"
#include "raylib.h"
#include "rlgl.h"
#include <cmath>
#include <deque>

// ROLLBACK_DESYNC : le lutin revient la ou il etait il y a quelques secondes,
// en gardant ce qu'il porte. Glitch instantane : une pression = un retour en arriere.
namespace {
// --- Reglages ---
constexpr float kRewind = 3.5f;   // secondes de retour en arriere

// --- Apercu : ou le retour en arriere ramenerait le lutin ---
constexpr int kTrailSegments = 70;      // segments de la trainee au sol
constexpr float kTrailRadius = 0.035f;  // m
constexpr float kTrailJump = 1.5f;      // m : au-dela entre deux echantillons (monde qui boucle), pas de trait
constexpr float kFlowSpeed = 1.1f;      // les etincelles remontent le temps en ~0,9 s
constexpr int kSparks = 4;
constexpr float kClockRadius = 0.6f;    // m, cadran sous le fantome
constexpr float kMinPreview = 0.6f;     // m : fantome plus proche du lutin que ca = pas d'apercu
const Color kGhost = { 90, 170, 255, 255 };

// --- Son a l'activation ---
constexpr int kSound = GLITCH_SFX_TELEPORT;
constexpr float kPitch = 1.f;

class Rollback : public Glitch {
public:
    const char* name() const override { return "ROLLBACK_DESYNC"; }
    const char* description() const override { return "Retour en arriere de 3 s (garde le cadeau)"; }
    bool instant() const override { return true; }

    void tick(const World& w, float dt) override
    {
        clock += dt;
        history.push_back({ clock, w.player.pos });
        while (history.size() > 1 && clock - history[1].t >= kRewind) history.pop_front();
    }

    void start(World& w) override
    {
        if (history.empty()) return;
        playGlitchSfx(kSound, kPitch);   // son de teleportation
        musicRewind(kRewind);            // la musique recule aussi, facon cassette
        w.player.pos = history.front().pos;   // la position la plus ancienne gardee (~3,5 s)
        w.player.vel = {};
        history.clear();
    }
    void update(World&, float) override {}
    void stop(World&) override {}

    // Apercu : fantome holographique a l'arrivee, echos sur le chemin, cadran qui tourne a l'envers,
    // trainee au sol parcourue par des etincelles qui remontent vers le passe
    void draw(const World& w) override
    {
        if (history.size() < 2) return;
        // Fantome sous le lutin (a l'arret, juste apres un retour) : rien a montrer
        if (dist(history.front().pos, w.player.pos) < kMinPreview) return;
        const float t = (float)GetTime();
        const float up = w.gravity >= 0 ? 1.f : -1.f;
        const Vec3& s = w.player.size;
        const float scale = s.y / 1.2f;
        auto feet = [&](Vec3 p) { return Vector3{ p.x, p.y - up * (s.y / 2 - 0.04f), p.z }; };

        // Lumiere additive sans ecrire la profondeur : rien ne cache rien
        rlDrawRenderBatchActive();
        rlDisableDepthMask();
        BeginBlendMode(BLEND_ADDITIVE);

        // Trainee : du present (fin de l'historique) vers le passe (debut), plus vive vers le passe
        const size_t n = history.size();
        const size_t step = n / kTrailSegments + 1;
        for (size_t i = step; i < n; i += step) {
            const Sample& a = history[i - step];
            const Sample& b = history[i];
            if (dist(a.pos, b.pos) > kTrailJump) continue;
            float age = (clock - a.t) / kRewind;   // 0 present -> 1 passe
            float wave = 0.5f + 0.5f * std::sin(age * 28.f - t * 9.f);   // vague qui file vers le passe
            unsigned char al = (unsigned char)(40.f + 120.f * age + 60.f * wave);
            DrawCylinderEx(feet(a.pos), feet(b.pos), kTrailRadius * scale, kTrailRadius * scale, 5,
                           { kGhost.r, kGhost.g, kGhost.b, al });
        }
        // Etincelles qui remontent le chemin vers le fantome
        for (int k = 0; k < kSparks; ++k) {
            float f = std::fmod(t * kFlowSpeed + (float)k / kSparks, 1.f);   // 0 present -> 1 passe
            size_t i = (size_t)((1.f - f) * (n - 1));
            Vector3 at = feet(history[i].pos);
            float sz = (0.09f + 0.05f * std::sin(t * 20.f + k)) * scale;
            DrawCube(at, sz, sz, sz, { 200, 235, 255, (unsigned char)(220 * std::sin(f * PI)) });
        }

        // Echos : le lutin aux deux tiers et au tiers du chemin, tres pales
        for (int k = 1; k <= 2; ++k) {
            const Vec3& e = history[n * k / 3].pos;
            if (dist(e, history.front().pos) > 0.5f && dist(e, w.player.pos) > 0.5f)
                drawPlayerGhost(w, e, { kGhost.r, kGhost.g, kGhost.b, (unsigned char)(25 + 20 * k) });
        }

        // Fantome : hologramme qui scintille, doubles decales rouge / cyan comme une image mal calee
        const Vec3& p = history.front().pos;
        float flicker = 0.75f + 0.25f * std::sin(t * 23.f) * std::sin(t * 7.f);
        if (GetRandomValue(0, 99) < 4) flicker = 0.2f;   // micro-coupure
        unsigned char ga = (unsigned char)(255.f * flicker);
        float jit = (GetRandomValue(0, 99) < 10 ? 0.06f : 0.02f) * scale;
        // Faisceau de projecteur : colonne bleutee qui monte du cadran, plus claire en bas
        Vector3 base = feet(p);
        float beamH = s.y * 1.15f, beamR = 0.38f * scale;
        Vector3 top = { base.x, base.y + up * beamH, base.z };
        DrawCylinderEx(base, top, beamR, beamR * 0.7f, 16, { 30, 70, 150, (unsigned char)(70.f * flicker) });
        DrawCylinderEx(base, { base.x, base.y + up * beamH * 0.3f, base.z }, beamR * 1.05f, beamR, 16,
                       { 50, 110, 220, (unsigned char)(60.f * flicker) });
        drawPlayerGhost(w, { p.x - jit, p.y, p.z }, { 255, 40, 120, (unsigned char)(ga / 5) });
        drawPlayerGhost(w, { p.x + jit, p.y, p.z }, { 40, 255, 255, (unsigned char)(ga / 4) });
        drawPlayerGhost(w, p, { 110, 200, 255, ga });

        // Cadran au sol : 12 graduations, aiguille qui tourne a l'envers
        Vector3 c = feet(p);
        float r = kClockRadius * scale;
        Color ring = { kGhost.r, kGhost.g, kGhost.b, 200 };
        DrawCircle3D(c, r, { 1.f, 0.f, 0.f }, 90.f, ring);
        DrawCircle3D(c, r * 0.92f, { 1.f, 0.f, 0.f }, 90.f, { kGhost.r, kGhost.g, kGhost.b, 90 });
        for (int k = 0; k < 12; ++k) {
            float a = k * PI / 6.f;
            float in = k % 3 == 0 ? 0.72f : 0.82f;
            DrawLine3D({ c.x + std::sin(a) * r * in, c.y, c.z + std::cos(a) * r * in },
                       { c.x + std::sin(a) * r * 0.92f, c.y, c.z + std::cos(a) * r * 0.92f }, ring);
        }
        float hand = -t * 4.f;
        Vector3 tip = { c.x + std::sin(hand) * r * 0.8f, c.y, c.z + std::cos(hand) * r * 0.8f };
        DrawCylinderEx(c, tip, 0.025f * scale, 0.01f * scale, 4, { 220, 240, 255, 230 });
        // Onde qui se resserre vers le centre (le temps est aspire)
        float wv = 1.f - std::fmod(t * 0.8f, 1.f);
        DrawCircle3D(c, r * (0.2f + 1.1f * wv), { 1.f, 0.f, 0.f }, 90.f,
                     { kGhost.r, kGhost.g, kGhost.b, (unsigned char)(160.f * (1.f - wv)) });

        EndBlendMode();
        rlDrawRenderBatchActive();
        rlEnableDepthMask();
    }

private:
    struct Sample { float t; Vec3 pos; };
    static float dist(Vec3 a, Vec3 b)
    {
        return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
    }
    std::deque<Sample> history;
    float clock = 0.f;
};
}

std::unique_ptr<Glitch> makeRollback() { return std::make_unique<Rollback>(); }
