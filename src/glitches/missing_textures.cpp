#include "core/contract.hpp"

// TEXTURE_NOT_FOUND : plus de textures, le monde n'est plus que du fil de fer...
// ...ce qui revele aussi la geometrie cachee (plateformes invisibles).
namespace {
class MissingTextures : public Glitch {
public:
    const char* name() const override { return "TEXTURE_NOT_FOUND"; }
    const char* description() const override { return "Revele les plateformes cachees"; }
    void start(World& w) override
    {
        owned = w.texturesVisible;
        w.texturesVisible = false;
    }
    void update(World&, float) override {}
    void stop(World& w) override
    {
        if (owned) w.texturesVisible = true;
        owned = false;
    }

private:
    bool owned = false;
};
}

std::unique_ptr<Glitch> makeMissingTextures() { return std::make_unique<MissingTextures>(); }
