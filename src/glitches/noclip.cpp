#include "core/contract.hpp"

// COLLISION_NOT_FOUND : les murs deviennent traversables (sol et plafond restent solides).
namespace {
class Noclip : public Glitch {
public:
    const char* name() const override { return "COLLISION_NOT_FOUND"; }
    const char* description() const override { return "Traverse les murs"; }
    void start(World& w) override
    {
        owned = !w.noclip;   // ne rend la main que si c'est nous qui l'avons active
        w.noclip = true;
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
