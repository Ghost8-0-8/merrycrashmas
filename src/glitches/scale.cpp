#include "core/contract.hpp"

// SCALE_NOT_FOUND : le lutin devient miniature. Il passe dans les conduits,
// mais saute et court moins (le moteur adapte saut et vitesse a sa taille).
namespace {
// --- Reglages ---
constexpr float kScale = 0.35f;

class Scale : public Glitch {
public:
    const char* name() const override { return "SCALE_NOT_FOUND"; }
    const char* description() const override { return "Lutin miniature : passe dans les conduits"; }
    void start(World& w) override { resize(w, kScale); }
    void update(World&, float) override {}
    void stop(World& w) override { resize(w, 1.f / kScale); }   // le moteur le decoince s'il regrandit dans un mur

private:
    static void resize(World& w, float k)
    {
        Entity& p = w.player;
        float oldH = p.size.y;
        p.size = { p.size.x * k, p.size.y * k, p.size.z * k };
        // Garde les pieds au meme endroit (du cote de la gravite)
        float down = w.gravity >= 0 ? -1.f : 1.f;
        p.pos.y += down * (oldH - p.size.y) / 2;
    }
};
}

std::unique_ptr<Glitch> makeScale() { return std::make_unique<Scale>(); }
