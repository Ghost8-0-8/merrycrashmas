#include "core/contract.hpp"
#include "ui/ui.hpp"
#include "player/player.hpp"

// ARRAY_OUT_OF_BOUNDS : le monde boucle. Sortir par un bord du niveau fait revenir
// par le bord oppose (gauche/droite, avant/arriere). Tomber dans le vide fait retomber
// du haut de la piece, etre aspire par le haut fait remonter depuis le sol.
namespace {
// --- Reglages ---
constexpr float kMargin = 3.f;   // distance sous le sol / au-dessus du plafond avant de boucler

// --- Son a l'activation ---
constexpr int kSound = GLITCH_SFX_1;
constexpr float kPitch = 1.3f;
// --- Son a chaque bouclage (court et aigu) ---
constexpr int kWrapSound = GLITCH_SFX_5;
constexpr float kWrapPitch = 1.5f;

class Wraparound : public Glitch {
public:
    const char* name() const override { return "ARRAY_OUT_OF_BOUNDS"; }
    const char* description() const override { return "Le monde boucle : sors d'un cote, reviens de l'autre"; }
    void start(World&) override { playGlitchSfx(kSound, kPitch); }
    void update(World& w, float) override
    {
        Entity& pl = w.player;
        Vec3& p = pl.pos;
        const Vec3 &lo = w.boundsMin, &hi = w.boundsMax;
        if (hi.x <= lo.x || hi.z <= lo.z) return;   // niveau sans limites declarees
        // On reapparait juste a l'interieur du bord oppose (pas dans le mur exterieur)
        const float hx = pl.size.x / 2 + 0.01f, hz = pl.size.z / 2 + 0.01f;
        const Vec3 before = p;
        if (p.x > hi.x) p.x = lo.x + hx;
        else if (p.x < lo.x) p.x = hi.x - hx;
        if (p.z > hi.z) p.z = lo.z + hz;
        else if (p.z < lo.z) p.z = hi.z - hz;
        bool wrappedY = true;
        if (p.y < lo.y - kMargin) p.y = hi.y - 1.f;        // tombe dans le vide : retombe du plafond
        else if (p.y > hi.y + kMargin) p.y = lo.y + 1.f;   // aspire par le haut : remonte du sol
        else wrappedY = false;
        if (wrappedY) {
            pl.vel.y = 0.f;   // repart sans vitesse : on a le temps de viser ou atterrir
            unstickPlayer(w);
        }
        if (wrappedY || p.x != before.x || p.z != before.z) playGlitchSfx(kWrapSound, kWrapPitch);
    }
    void stop(World&) override {}
};
}

std::unique_ptr<Glitch> makeWraparound() { return std::make_unique<Wraparound>(); }
