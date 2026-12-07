#include "core/contract.hpp"
#include "ui/ui.hpp"
#include <algorithm>
#include <cmath>

// REINDEER_OVERFLOW : chaque renne du niveau est duplique en escalier.
// La direction de l'escalier est le vel du renne (convention du niveau), +x par defaut.
// Les copies sont solides : elles servent de marches et de ponts.
namespace {
// --- Reglages ---
constexpr int kCopies = 4;            // nombre de copies par renne
constexpr float kStepUp = 0.8f;       // hauteur gagnee par copie (saut max 1,4 m)

// --- Son a l'activation ---
constexpr int kSound = GLITCH_SFX_3;
constexpr float kPitch = 1.f;

class DuplicatedReindeer : public Glitch {
public:
    const char* name() const override { return "REINDEER_OVERFLOW"; }
    const char* description() const override { return "Les rennes forment un escalier"; }

    void start(World& w) override
    {
        playGlitchSfx(kSound, kPitch);
        spawned.clear();
        std::vector<Entity> originals;
        for (const Entity& e : w.entities)
            if (e.kind == Kind::Reindeer) originals.push_back(e);
        for (const Entity& r : originals) {
            float dx = r.vel.x, dz = r.vel.z;
            float len = std::sqrt(dx * dx + dz * dz);
            if (len == 0.f) { dx = 1.f; dz = 0.f; } else { dx /= len; dz /= len; }
            float step = std::fabs(dx) * r.size.x + std::fabs(dz) * r.size.z;   // copies bout a bout
            for (int k = 1; k <= kCopies; ++k) {
                Entity c = r;
                c.pos.x += dx * step * k;
                c.pos.z += dz * step * k;
                c.pos.y += kStepUp * k;
                w.entities.push_back(c);
                spawned.push_back(c.pos);
            }
        }
    }

    void update(World&, float) override {}

    void stop(World& w) override
    {
        // Retire exactement les copies creees (reperees par leur position, jamais deplacees)
        auto& E = w.entities;
        E.erase(std::remove_if(E.begin(), E.end(), [&](const Entity& e) {
            if (e.kind != Kind::Reindeer) return false;
            return std::any_of(spawned.begin(), spawned.end(), [&](const Vec3& p) {
                return p.x == e.pos.x && p.y == e.pos.y && p.z == e.pos.z;
            });
        }), E.end());
        spawned.clear();
    }

private:
    std::vector<Vec3> spawned;
};
}

std::unique_ptr<Glitch> makeDuplicatedReindeer() { return std::make_unique<DuplicatedReindeer>(); }
