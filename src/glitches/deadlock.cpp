#include "core/contract.hpp"
#include "ui/ui.hpp"

// THREAD_DEADLOCK : tout ce qui bouge se fige (plateformes, presses, lasers).
namespace {
// --- Son a l'activation ---
constexpr int kSound = GLITCH_SFX_4;
constexpr float kPitch = 0.6f;

class Deadlock : public Glitch {
public:
    const char* name() const override { return "THREAD_DEADLOCK"; }
    const char* description() const override { return "Fige tout ce qui bouge (pieges compris)"; }
    void start(World& w) override
    {
        owned = !w.frozen;
        w.frozen = true;
        playGlitchSfx(kSound, kPitch);   // grave : tout se fige
    }
    void update(World&, float) override {}
    void stop(World& w) override
    {
        if (owned) w.frozen = false;
        owned = false;
    }

private:
    bool owned = false;
};
}

std::unique_ptr<Glitch> makeDeadlock() { return std::make_unique<Deadlock>(); }
