#include "core/contract.hpp"
#include "ui/ui.hpp"
#include "raylib.h"
#include <deque>

// ROLLBACK_DESYNC : le lutin revient la ou il etait il y a quelques secondes,
// en gardant ce qu'il porte. Glitch instantane : une pression = un retour en arriere.
namespace {
// --- Reglages ---
constexpr float kRewind = 3.5f;   // secondes de retour en arriere

// --- Son a l'activation ---
constexpr int kSound = GLITCH_SFX_5;
constexpr float kPitch = 0.8f;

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
        playGlitchSfx(kSound, kPitch);   // un peu grave : rembobinage
        w.player.pos = history.front().pos;   // la position la plus ancienne gardee (~3,5 s)
        w.player.vel = {};
        history.clear();
    }
    void update(World&, float) override {}
    void stop(World&) override {}

    // Fantome : ou le retour en arriere ramenerait le lutin
    void draw(const World& w) override
    {
        if (history.empty()) return;
        const Vec3& p = history.front().pos;
        const Vec3& s = w.player.size;
        DrawCubeWires({ p.x, p.y, p.z }, s.x, s.y, s.z, { 120, 200, 255, 160 });
        DrawCube({ p.x, p.y, p.z }, s.x * 0.9f, s.y * 0.9f, s.z * 0.9f, { 120, 200, 255, 50 });
    }

private:
    struct Sample { float t; Vec3 pos; };
    std::deque<Sample> history;
    float clock = 0.f;
};
}

std::unique_ptr<Glitch> makeRollback() { return std::make_unique<Rollback>(); }
