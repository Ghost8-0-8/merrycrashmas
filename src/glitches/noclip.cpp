#include "core/contract.hpp"
#include "ui/ui.hpp"

// COLLISION_NOT_FOUND : les murs deviennent traversables (sol et plafond restent solides).
namespace {
// --- Son a l'activation ---
constexpr int kSound = GLITCH_SFX_2;
constexpr float kPitch = 1.f;

class Noclip : public Glitch {
public:
    const char* name() const override { return "COLLISION_NOT_FOUND"; }
    const char* description() const override { return "Traverse les murs"; }
    void start(World& w) override
    {
        owned = !w.noclip;   // ne rend la main que si c'est nous qui l'avons active
        w.noclip = true;
        playGlitchSfx(kSound, kPitch);
    }
    void update(World&, float) override {}
    void stop(World& w) override
    {
        if (owned) w.noclip = false;
        owned = false;
    }

private:
    bool owned = false;
};
}

std::unique_ptr<Glitch> makeNoclip() { return std::make_unique<Noclip>(); }
