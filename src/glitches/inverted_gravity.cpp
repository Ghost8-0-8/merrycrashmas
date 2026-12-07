#include "core/contract.hpp"
#include "ui/ui.hpp"

// GRAVITY_OVERFLOW : la gravite s'inverse, on marche au plafond.
namespace {
// --- Son a l'activation ---
constexpr int kSound = GLITCH_SFX_1;
constexpr float kPitch = 1.f;

class InvertedGravity : public Glitch {
public:
    const char* name() const override { return "GRAVITY_OVERFLOW"; }
    const char* description() const override { return "Marche au plafond"; }
    void start(World& w) override
    {
        w.gravity = -w.gravity;   // relatif : se cumule avec d'autres glitchs
        playGlitchSfx(kSound, kPitch);
    }
    void update(World&, float) override {}
    void stop(World& w) override { w.gravity = -w.gravity; }
};
}

std::unique_ptr<Glitch> makeInvertedGravity() { return std::make_unique<InvertedGravity>(); }
