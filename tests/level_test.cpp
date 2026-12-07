// Banc de test des niveaux, sans fenetre : rejoue un scenario de commandes (marcher, sauter,
// activer un bug, ramasser, livrer) avec la vraie physique du lutin, les vrais glitchs et les
// vrais niveaux, au pas fixe du jeu (1/120 s). Un niveau passe si toutes ses cheminees sont
// livrees avant la fin du chrono, sans chute, piege, surchauffe ni bug refuse.
//
//   cmake --build build --target level_test
//   ./build/level_test            (Windows : build/Release/level_test.exe)   tous les scenarios
//   ./build/level_test 9 10       seulement ces niveaux
#include "core/contract.hpp"
#include "glitches/registry.hpp"
#include "level/level.hpp"
#include "player/player.hpp"
#include "ui/ui.hpp"
#include "raylib.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

// --- Sons et HUD : rien a jouer ni a dessiner ici ---
bool loadAssets() { return true; }
void unloadAssets() {}
void drawHUD(const World&) {}
void playSfx(int) {}
void playLevelUp() {}
void playFootstep(float) {}
void playGlitchSfx(int, float) {}
void updateMusic(int, float) {}

namespace {
constexpr float kDt = 1.f / 120.f;   // pas fixe du jeu (Game::kFixedStep)
// Surchauffe : memes reglages que game.cpp (kCrashPhaseHeat : finale, phase 2)
constexpr float kHeatPerExtraBug = 0.08f, kCoolOneBug = 0.05f, kCoolNoBug = 0.2f, kCrashPhaseHeat = 2.f;

bool blocks(const World& w, const Entity& e)
{
    return e.solid && (e.kind != Kind::Wall || !w.noclip);
}

bool overlaps(const Entity& a, const Entity& b)
{
    return std::fabs(a.pos.x - b.pos.x) * 2 < a.size.x + b.size.x
        && std::fabs(a.pos.y - b.pos.y) * 2 < a.size.y + b.size.y
        && std::fabs(a.pos.z - b.pos.z) * 2 < a.size.z + b.size.z;
}

// --- Simulation : reprend Game::stepPlaying et Game::toggleGlitch ---
struct Sim {
    World w;
    std::vector<std::unique_ptr<Glitch>> glitches;
    std::vector<Glitch*> active;
    int level = 0;
    float heat = 0.f, t = 0.f;
    bool crashPhase = false;   // finale : cheminees livrees, la surchauffe fait gagner
    bool serverDown = false;   // finale terminee (serveur plante en phase 2)
    PlayerInput in;
    std::string error;

    void start(int index)
    {
        level = index;
        w = World{};
        glitches = makeGlitches();
        active.clear();
        buildLevel(w, index);
        resetPlayerMotion();
        heat = t = 0.f;
        crashPhase = serverDown = false;
    }
    bool isActive(const Glitch* g) const { return std::find(active.begin(), active.end(), g) != active.end(); }

    // Touche k (1 a 8). Faux si le moteur refuse (bug verrouille, ACCESS DENIED, OUT OF MEMORY)
    bool toggle(int k)
    {
        size_t i = (size_t)(k - 1);
        if (i >= glitches.size()) return false;
        Glitch* g = glitches[i].get();
        if ((int)i >= levelInfo(level).bugs && !isActive(g)) return fail("bug %d verrouille", k);
        bool wasStuck = playerStuck(w);
        if (g->instant()) {
            Entity saved = w.player;
            g->start(w);
            g->stop(w);
            if (!wasStuck && playerStuck(w) && !unstickPlayer(w)) {
                w.player = saved;
                return fail("OUT OF MEMORY (%s)", g->name());
            }
            resetPlayerMotion();
            return true;
        }
        auto it = std::find(active.begin(), active.end(), g);
        if (it != active.end()) {
            g->stop(w);
            if (playerStuck(w)) {
                if (!wasStuck) { g->start(w); return fail("ACCESS DENIED (%s)", g->name()); }
                unstickPlayer(w);
            }
            active.erase(it);
        } else {
            g->start(w);
            if (!wasStuck && playerStuck(w) && !unstickPlayer(w)) { g->stop(w); return fail("OUT OF MEMORY (%s)", g->name()); }
            active.push_back(g);
        }
        return true;
    }

    bool step()
    {
        if (serverDown) return true;   // finale gagnee : le jeu passe au crash anime
        w.timeLeft -= kDt;
        t += kDt;
        for (int i = 0; i < std::min(levelInfo(level).bugs, (int)glitches.size()); ++i) glitches[i]->tick(w, kDt);
        for (Glitch* g : active) g->update(w, kDt);
        bool crushed = updateMovers(w, kDt);
        updatePlayer(w, kDt, in);
        in.jumpPressed = in.interact = false;   // un appui = un seul pas
        int n = (int)active.size();
        if (n >= 2) heat += (n - 1) * kHeatPerExtraBug * (crashPhase ? kCrashPhaseHeat : 1.f) * kDt;
        else heat -= (n == 1 ? kCoolOneBug : kCoolNoBug) * kDt;
        heat = std::clamp(heat, 0.f, 1.f);
        if (heat >= 1.f && crashPhase) { serverDown = true; return true; }
        if (heat >= 1.f) return fail("CPU OVERHEAT");
        if (isOutOfLevel(w)) return fail("SEGMENTATION FAULT (tombe hors du niveau)");
        if (crushed || touchesHazard(w)) return fail("KERNEL PANIC (piege ou ecrase)");
        int total = chimneyCount(w);
        if (levelInfo(level).finale && total > 0 && chimneysDelivered(w) == total) crashPhase = true;
        if (w.timeLeft <= 0.f) return fail("chrono ecoule");
        return true;
    }

    // Au sol : un solide juste sous les pieds (dans le sens de la gravite)
    bool onGround() const
    {
        Entity p = w.player;
        p.pos.y -= (w.gravity >= 0 ? 1.f : -1.f) * 0.02f;
        for (const Entity& e : w.entities)
            if (blocks(w, e) && overlaps(p, e)) return true;
        return false;
    }

    template <typename... A> bool fail(const char* fmt, A... a)
    {
        char buf[256];
        std::snprintf(buf, sizeof buf, fmt, a...);
        if (error.empty()) error = buf;
        return false;
    }
};

// --- Scenario : suite d'actions, chacune avancee pas a pas jusqu'a ce qu'elle soit finie ---
struct Bot {
    bool hasTarget = false;
    float tx = 0.f, tz = 0.f, tol = 0.25f;
    float jumpHold = 0.f;
};

struct Action {
    std::string label;
    std::function<bool(Sim&, Bot&)> begin;   // une fois ; faux = echec
    std::function<bool(Sim&, Bot&)> done;    // a chaque pas ; vrai = action terminee
    float timeout = 12.f;
};

using Script = std::vector<Action>;

// Commandes de deplacement vers la cible (camera fixe, yaw 0 : avant = +z, droite = -x)
void steer(Sim& s, Bot& b)
{
    s.in.fwd = s.in.side = 0.f;
    s.in.camYaw = 0.f;
    s.in.jumpDown = b.jumpHold > 0.f;
    if (b.jumpHold > 0.f) b.jumpHold -= kDt;
    if (!b.hasTarget) return;
    float dx = b.tx - s.w.player.pos.x, dz = b.tz - s.w.player.pos.z;
    float d = std::sqrt(dx * dx + dz * dz);
    float v = std::sqrt(s.w.player.vel.x * s.w.player.vel.x + s.w.player.vel.z * s.w.player.vel.z);
    float brake = v * v / (2.f * 80.f);   // distance de freinage au sol
    if (d < std::max(0.03f, std::min(b.tol, brake + 0.03f))) return;
    s.in.fwd = dz / d;
    s.in.side = -dx / d;
}

float distTo(const Sim& s, float x, float z)
{
    float dx = x - s.w.player.pos.x, dz = z - s.w.player.pos.z;
    return std::sqrt(dx * dx + dz * dz);
}

// Marcher jusqu'a (x, z), au sol
Action go(float x, float z, float tol = 0.25f)
{
    char l[64];
    std::snprintf(l, sizeof l, "go(%.1f, %.1f)", x, z);
    return { l, [=](Sim&, Bot& b) { b.hasTarget = true; b.tx = x; b.tz = z; b.tol = tol; return true; },
             [=](Sim& s, Bot&) { return distTo(s, x, z) < tol && s.onGround(); } };
}
// Viser (x, z) sans attendre (on continue de courir pendant un saut)
Action aim(float x, float z)
{
    char l[64];
    std::snprintf(l, sizeof l, "aim(%.1f, %.1f)", x, z);
    return { l, [=](Sim&, Bot& b) { b.hasTarget = true; b.tx = x; b.tz = z; b.tol = 0.1f; return true; },
             [](Sim&, Bot&) { return true; } };
}
// Marcher jusqu'au cadeau le plus proche (ils reapparaissent au hasard sur la pile)
Action toGift()
{
    auto target = [](Sim& s, Bot& b) {
        float best = 1e9f;
        for (const Entity& e : s.w.entities) {
            if (e.kind != Kind::Gift) continue;
            float d = distTo(s, e.pos.x, e.pos.z);
            if (d < best) { best = d; b.tx = e.pos.x; b.tz = e.pos.z; }
        }
        return best < 1e9f;
    };
    return { "toGift", [=](Sim& s, Bot& b) { b.hasTarget = true; b.tol = 0.6f; return target(s, b); },
             [](Sim& s, Bot& b) { return distTo(s, b.tx, b.tz) < 0.8f && s.onGround(); } };
}
Action halt()
{
    return { "halt", [](Sim&, Bot& b) { b.hasTarget = false; return true; }, [](Sim&, Bot&) { return true; } };
}
// Sauter (Espace tenu `hold` secondes), sans attendre l'atterrissage
Action jump(float hold = 0.5f)
{
    return { "jump", [=](Sim& s, Bot& b) { s.in.jumpPressed = true; b.jumpHold = hold; return true; },
             [](Sim&, Bot& b) { return b.jumpHold <= 0.f; } };
}
// Attendre d'etre pose au sol
Action land(float timeout = 6.f)
{
    Action a{ "land", [](Sim&, Bot&) { return true; }, [](Sim& s, Bot&) { return s.onGround() && std::fabs(s.w.player.vel.y) < 0.01f; } };
    a.timeout = timeout;
    return a;
}
Action wait(float sec)
{
    auto t0 = std::make_shared<float>(0.f);
    char l[32];
    std::snprintf(l, sizeof l, "wait(%.2f)", sec);
    return { l, [=](Sim& s, Bot&) { *t0 = s.t; return true; }, [=](Sim& s, Bot&) { return s.t - *t0 >= sec; }, sec + 1.f };
}
// Attendre une condition (ex. altitude atteinte)
Action until(const char* label, std::function<bool(const Sim&)> pred, float timeout = 8.f)
{
    return { label, [](Sim&, Bot&) { return true; }, [=](Sim& s, Bot&) { return pred(s); }, timeout };
}
Action bug(int k)
{
    char l[16];
    std::snprintf(l, sizeof l, "bug(%d)", k);
    return { l, [=](Sim& s, Bot&) { return s.toggle(k); }, [](Sim&, Bot&) { return true; } };
}
// E : ramasser (mains vides) ou livrer (cadeau en main) ; echoue si rien ne se passe
Action use()
{
    auto before = std::make_shared<int>(0);
    return { "use",
             [=](Sim& s, Bot&) { *before = s.w.carryingGift ? 1 + chimneysDelivered(s.w) * 2 : 0; s.in.interact = true; return true; },
             [=](Sim& s, Bot&) { return (s.w.carryingGift ? 1 + chimneysDelivered(s.w) * 2 : 0) != *before; }, 0.05f };
}
Action pick() { Action a = use(); a.label = "pick"; return a; }
Action deliver() { Action a = use(); a.label = "deliver"; return a; }
// Altitude des pieds (cote gravite)
float feet(const Sim& s)
{
    return s.w.player.pos.y - (s.w.gravity >= 0 ? 1.f : -1.f) * s.w.player.size.y / 2;
}
Action above(float y) { return until("feet above", [=](const Sim& s) { return feet(s) > y; }); }
Action below(float y) { return until("feet below", [=](const Sim& s) { return feet(s) < y; }); }

bool run(int index, const Script& script, bool verbose, const char* blocked = nullptr)
{
    Sim s;
    s.start(index);
    if (verbose)
        for (const Entity& e : s.w.entities)
            if (e.model == -1)
                std::printf("    foyer : x %.2f..%.2f, z %.2f..%.2f, haut %.1f m\n", e.pos.x - e.size.x / 2, e.pos.x + e.size.x / 2,
                            e.pos.z - e.size.z / 2, e.pos.z + e.size.z / 2, e.pos.y + e.size.y / 2);
    Bot b;
    const LevelInfo& info = levelInfo(index);
    for (size_t i = 0; i < script.size(); ++i) {
        const Action& a = script[i];
        if (!a.begin(s, b)) {
            std::printf("  ECHEC niveau %d, action %zu %s : %s\n", index, i, a.label.c_str(), s.error.c_str());
            return false;
        }
        float t0 = s.t;
        while (!a.done(s, b)) {
            if (s.t - t0 > a.timeout) {
                s.fail("delai depasse");
                break;
            }
            steer(s, b);
            // Serveur plante (finale) : le temps ne s'ecoule plus, une action qui attendrait tournerait sans fin
            if (!s.step() || s.serverDown) break;
        }
        const Vec3& p = s.w.player.pos;
        if (verbose)
            std::printf("    %6.2fs  %-18s pos (%.2f, %.2f, %.2f)  chaleur %3.0f%%  livrees %d\n", s.t, a.label.c_str(), p.x, p.y, p.z,
                        s.heat * 100.f, chimneysDelivered(s.w));
        if (!s.error.empty() && blocked) {
            std::printf("  OK    niveau %d, raccourci bloque (%s) : %s\n", index, blocked, s.error.c_str());
            return true;
        }
        if (!s.error.empty()) {
            std::printf("  ECHEC niveau %d, action %zu %s : %s, pos (%.2f, %.2f, %.2f), t = %.2f s\n", index, i, a.label.c_str(),
                        s.error.c_str(), p.x, p.y, p.z, s.t);
            return false;
        }
    }
    int total = chimneyCount(s.w), done = chimneysDelivered(s.w);
    if (blocked) {
        std::printf("  ECHEC niveau %d, le raccourci passe (%s)\n", index, blocked);
        return false;
    }
    bool ok = done == total && (!info.finale || s.serverDown);   // finale : il faut aussi faire planter le serveur
    std::printf("  %s niveau %d \"%s\" : %d / %d cheminees%s en %.1f s (chrono %.0f s)\n", ok ? "OK   " : "ECHEC", index, info.name, done,
                total, info.finale ? (s.serverDown ? " + serveur plante" : ", serveur debout") : "", s.t, info.time);
    return ok;
}

// ---------------------------------------------------------------------------
// Scenarios : une solution par niveau du mode histoire
// ---------------------------------------------------------------------------
std::vector<std::pair<int, Script>> scenarios();
// Raccourcis qui doivent echouer (le scenario doit planter ou se bloquer avant la fin)
struct Shortcut { int index; const char* name; Script script; };
std::vector<Shortcut> shortcuts();
}

int main(int argc, char** argv)
{
    SetTraceLogLevel(LOG_WARNING);
    bool verbose = false;
    std::vector<int> only;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "-v") verbose = true;
        else only.push_back(std::atoi(argv[i]));
    }
    int failed = 0, ran = 0;
    for (auto& [index, script] : scenarios()) {
        if (!only.empty() && std::find(only.begin(), only.end(), index) == only.end()) continue;
        ++ran;
        failed += !run(index, script, verbose);
    }
    for (auto& sc : shortcuts()) {
        if (!only.empty() && std::find(only.begin(), only.end(), sc.index) == only.end()) continue;
        ++ran;
        failed += !run(sc.index, sc.script, verbose, sc.name);
    }
    // Mode histoire : chaque cheminee a un indice (affiche si le joueur bloque)
    for (int i = firstStoryLevel(); i < levelCount() && only.empty(); ++i) {
        World w;
        buildLevel(w, i);
        int missing = 0;
        for (const Entity& e : w.entities) missing += e.kind == Kind::Chimney && !chimneyHint(e);
        ++ran;
        failed += missing > 0;
        std::printf("  %s niveau %d : %d cheminee(s) sans indice\n", missing ? "ECHEC" : "OK   ", i, missing);
    }
    std::printf("%d / %d scenarios reussis\n", ran - failed, ran);
    return failed ? 1 : 0;
}

namespace {
// Ecriture des scenarios : b << action << action ... ; hop = viser, sauter, atterrir
struct B {
    Script s;
    B& operator<<(Action a) { s.push_back(std::move(a)); return *this; }
    B& hop(float x, float z, float hold = 0.5f) { return *this << aim(x, z) << jump(hold) << land(); }
};

// Bas du piege mobile le plus proche de (x, z)
float hazardBottom(const Sim& s, float x, float z)
{
    float best = 1e9f, bottom = 0.f;
    for (const Entity& e : s.w.entities) {
        if (e.kind != Kind::Hazard) continue;
        float d = std::fabs(e.pos.x - x) + std::fabs(e.pos.z - z);
        if (d < best) { best = d; bottom = e.pos.y - e.size.y / 2; }
    }
    return bottom;
}
Action hazardUp(float x, float z, float minBottom)
{
    return until("hazard up", [=](const Sim& s) { return hazardBottom(s, x, z) > minBottom; });
}
// Tous les lasers de cette periode au milieu de la piece (|z| < 2)
Action lasersCentered(float period)
{
    return until("lasers centered", [=](const Sim& s) {
        for (const Entity& e : s.w.entities)
            if (e.kind == Kind::Hazard && e.period == period && std::fabs(e.pos.z) > 2.f) return false;
        return true;
    });
}
Action xBelow(float x) { return until("x below", [=](const Sim& s) { return s.w.player.pos.x < x; }); }
Action xAbove(float x) { return until("x above", [=](const Sim& s) { return s.w.player.pos.x > x; }); }
Action zBelow(float z) { return until("z below", [=](const Sim& s) { return s.w.player.pos.z < z; }); }
Action zAbove(float z) { return until("z above", [=](const Sim& s) { return s.w.player.pos.z > z; }); }
Action serverDown() { return until("serveur plante", [](const Sim& s) { return s.serverDown; }); }

// Finale : les trois livraisons (la phase 2 commence apres)
void finaleDeliveries(B& b)
{
    // C3 : corniche du pare-feu par l'escalier de rennes, presse figee (rennes + interblocage), redescente
    b << toGift() << pick() << go(-3.f, 8.f) << bug(3);
    b.hop(-1.2f, 8.f).hop(0.4f, 8.f).hop(2.f, 8.f).hop(3.6f, 8.f).hop(5.2f, 8.f);
    b << go(7.f, 8.1f, 0.1f) << bug(3) << hazardUp(9.5f, 8.1f, 5.6f) << bug(8) << go(11.4f, 8.1f, 0.1f) << deliver()
      << go(7.f, 8.1f, 0.1f) << bug(8) << go(4.f, 8.1f) << land();
    // C2 : pile, conduit nord en miniature, le monde boucle dans le compartiment sud ; sortie par le conduit sud
    b << toGift() << pick() << go(-6.5f, 7.6f) << go(-6.5f, 8.4f, 0.05f) << bug(7) << bug(6) << aim(-6.5f, 10.f)
      << zBelow(0.f) << halt() << bug(6) << go(-6.3f, -8.2f, 0.1f) << deliver() << go(-6.5f, -8.6f, 0.05f) << bug(6)
      << aim(-6.5f, -10.f) << zAbove(0.f) << halt() << bug(6) << go(-6.5f, 7.5f, 0.1f) << bug(7);
    // C1 : coeur du serveur, par le plafond et a travers la cage (gravite + clipping)
    b << toGift() << pick() << go(-3.f, 0.f) << bug(1) << land() << bug(2) << go(-0.3f, 0.f, 0.1f) << bug(2) << bug(1)
      << land() << go(-0.1f, 0.f, 0.1f) << deliver();
}

std::vector<std::pair<int, Script>> scenarios()
{
    std::vector<std::pair<int, Script>> all;
    // Niveau 0 : controle du banc lui-meme (aucun bug)
    all.push_back({ 0, {
        toGift(), pick(), go(7.4f, -5.5f), deliver(),
        toGift(), pick(), go(0.f, 4.f), aim(1.5f, 4.f), jump(), land(), aim(3.f, 4.f), jump(), land(),
        aim(6.3f, 4.f), jump(), land(), go(6.3f, 4.f), deliver(),
    } });

    // Histoire 1 : Recette
    {
        B b;
        // C3 : reserve sans sol, chemin invisible (clipping + textures)
        b << toGift() << pick() << go(-7.6f, 4.7f) << bug(2) << bug(4) << go(-9.5f, 4.7f) << go(-11.f, 4.7f)
          << go(-11.f, 6.f) << deliver() << go(-11.f, 4.7f) << go(-7.4f, 4.7f, 0.1f) << bug(2) << bug(4);
        // Pont de rennes vers l'est
        auto bridgeEast = [&] {
            b << bug(3) << go(-6.4f, 0.f);
            b.hop(-4.8f, 0.f).hop(-3.2f, 0.f).hop(-1.6f, 0.f).hop(0.f, 0.f).hop(1.6f, 0.f).hop(5.5f, 0.f);
        };
        b << toGift() << pick();
        bridgeEast();
        b << bug(3);
        // C1 : salle suspendue (gravite + clipping)
        b << bug(1) << land() << go(6.4f, -5.f) << bug(2) << go(8.1f, -5.f, 0.1f) << bug(2) << bug(1) << land() << deliver();
        b << bug(2) << go(6.f, -5.f) << land() << bug(2);
        // Pont retour
        b << bug(3) << go(6.6f, -5.5f);
        b.hop(4.8f, -5.5f).hop(3.2f, -5.5f).hop(1.6f, -5.5f).hop(0.f, -5.5f).hop(-1.6f, -5.5f).hop(-5.5f, -5.5f);
        b << bug(3);
        // C2 : escalier de rennes, marche invisible, bloc (rennes + textures)
        b << toGift() << pick();
        bridgeEast();
        b << go(12.f, -3.f);
        b.hop(12.f, -1.f).hop(12.f, 0.6f).hop(12.f, 2.2f).hop(12.f, 3.8f).hop(12.f, 5.4f);
        b << bug(4);
        b.hop(9.1f, 5.7f).hop(5.9f, 5.6f);
        b << deliver();
        all.push_back({ 9, b.s });
    }

    // Histoire 2 : Regression
    {
        B b;
        // C2 : puits sous la grille (miniature + retour en arriere)
        b << toGift() << pick() << go(-3.f, 3.3f) << bug(7) << go(-3.f, 4.f, 0.1f) << deliver() << bug(5) << land() << bug(7);
        // C1 : chambre forte (gravite + monde qui boucle), sortie par la fente du sol
        b << toGift() << pick() << go(1.2f, -5.f) << bug(1) << land() << bug(6) << go(3.6f, -5.f) << bug(1) << land()
          << go(3.9f, -4.5f) << deliver() << go(3.f, -6.f, 0.1f) << above(3.f) << land() << bug(6) << go(1.f, -6.f) << land();
        // C3 : escalier de rennes jusqu'a l'ouverture nord, on boucle dans le compartiment sud
        b << toGift() << pick() << bug(3) << go(9.f, -0.8f);
        b.hop(9.f, 0.8f).hop(9.f, 2.4f).hop(9.f, 4.f).hop(9.f, 5.6f).hop(9.f, 7.2f);
        b << bug(6) << aim(9.f, 9.5f) << zBelow(0.f) << go(9.f, -7.2f) << deliver();
        all.push_back({ 10, b.s });
    }

    // Histoire 3 : Montee en charge
    {
        B b;
        // C1 : broyeur fige en haut, conduit au ras du sol (interblocage + miniature)
        b << toGift() << pick() << go(-1.f, 0.3f) << hazardUp(-1.f, 2.f, 2.f) << bug(8) << bug(7) << go(-1.f, 4.f, 0.1f)
          << go(-0.6f, 5.4f, 0.1f) << deliver() << go(-1.f, 4.f, 0.1f) << go(-1.f, 0.3f, 0.1f) << bug(7) << bug(8);
        // C3 : salle noire par le conduit du plafond (gravite + miniature + textures)
        b << toGift() << pick() << go(-1.f, -1.5f) << bug(1) << land() << go(-1.f, -2.6f, 0.1f) << bug(7)
          << go(-1.f, -4.3f, 0.1f) << bug(7) << bug(4) << go(0.f, -6.2f) << bug(1) << land() << deliver() << bug(4);
        b << bug(1) << land() << go(-1.f, -4.f, 0.1f) << bug(7) << go(-1.f, -2.3f, 0.1f) << bug(7) << bug(1) << land();
        // C2 : salle suspendue de la halle aux lasers (interblocage + gravite + clipping)
        b << toGift() << pick() << go(7.f, -5.5f) << lasersCentered(2.5f) << bug(8) << bug(1) << land() << go(8.1f, -5.5f, 0.1f)
          << bug(2) << go(9.8f, -5.5f, 0.1f) << bug(2) << deliver();
        all.push_back({ 11, b.s });
    }

    // Histoire 4 : Mise en production
    {
        B b;
        // C2 : grenier par le conduit en haut de l'escalier (rennes + miniature + retour en arriere)
        b << toGift() << pick() << bug(3) << go(-0.5f, -5.4f);
        b.hop(-0.5f, -3.2f).hop(-0.5f, -1.6f).hop(-0.5f, 0.f).hop(-0.5f, 1.6f).hop(-0.5f, 3.2f);
        b << bug(7) << go(-0.5f, 5.2f, 0.1f) << deliver() << bug(5) << land() << bug(7) << bug(3) << land();
        // C1 : pare-feu, par le mur est (clipping + monde qui boucle), puis figer deux fois (interblocage)
        b << toGift() << pick() << go(13.f, 0.f) << bug(2) << bug(6) << aim(16.f, 0.f) << xBelow(0.f) << halt()
          << bug(2) << bug(6) << land();
        b << hazardUp(-12.5f, 0.f, 1.5f) << bug(8) << go(-11.7f, 0.f, 0.05f) << bug(8) << hazardUp(-10.9f, 0.f, 1.5f) << bug(8)
          << go(-9.95f, 0.f, 0.05f) << deliver() << go(-11.7f, 0.f, 0.05f) << bug(8) << hazardUp(-12.5f, 0.f, 1.5f) << bug(8)
          << go(-13.7f, 0.f, 0.05f) << bug(2) << bug(6) << aim(-16.f, 0.f) << xAbove(0.f) << halt() << bug(2) << bug(6) << land()
          << bug(8);
        // C3 : ile invisible sous laquelle pend la cheminee (gravite + monde qui boucle + textures)
        b << go(-4.f, 2.f) << toGift() << pick() << go(1.4f, -5.5f) << bug(1) << land() << bug(6) << bug(4) << go(9.f, -5.f) << deliver();
        all.push_back({ 12, b.s });
    }

    // Finale : Ecran bleu (trois cheminees, puis faire planter le serveur)
    {
        B b;
        finaleDeliveries(b);
        // Phase 2 : trois bugs a la fois, la surchauffe fait planter le serveur
        b << bug(2) << bug(4) << bug(8) << serverDown();
        all.push_back({ 13, b.s });
    }
    return all;
}

std::vector<Shortcut> shortcuts()
{
    std::vector<Shortcut> all;
    {   // Histoire 1, C2 : sauter du haut de l'escalier au bloc sans la marche invisible
        B b;
        b << toGift() << pick() << bug(3) << go(-6.4f, 0.f);
        b.hop(-4.8f, 0.f).hop(-3.2f, 0.f).hop(-1.6f, 0.f).hop(0.f, 0.f).hop(1.6f, 0.f).hop(5.5f, 0.f);
        b << go(12.f, -3.f);
        b.hop(12.f, -1.f).hop(12.f, 0.6f).hop(12.f, 2.2f).hop(12.f, 3.8f).hop(12.f, 5.4f);
        b << go(12.f, 5.7f, 0.1f) << go(11.6f, 5.7f, 0.05f) << aim(5.9f, 5.7f) << jump(0.6f) << land() << above(5.f);
        all.push_back({ 9, "bloc sans marche invisible", b.s });
    }
    {   // Histoire 1, C1 : salle suspendue sans clipping
        B b;
        b << toGift() << pick() << bug(3) << go(-6.4f, 0.f);
        b.hop(-4.8f, 0.f).hop(-3.2f, 0.f).hop(-1.6f, 0.f).hop(0.f, 0.f).hop(1.6f, 0.f).hop(5.5f, 0.f);
        b << bug(3) << bug(1) << land() << go(8.1f, -5.f, 0.1f);
        all.push_back({ 9, "salle suspendue sans clipping", b.s });
    }
    {   // Histoire 2, C2 : la grille ne laisse pas passer un lutin normal
        B b;
        b << toGift() << pick() << go(-3.f, 4.f, 0.05f) << below(-0.5f);
        all.push_back({ 10, "puits sans miniature", b.s });
    }
    {   // Histoire 2, C1 : chambre forte par le plafond sans le monde qui boucle
        B b;
        b << toGift() << pick() << go(1.2f, -5.f) << bug(1) << land() << go(3.6f, -5.f);
        all.push_back({ 10, "chambre forte sans boucle", b.s });
    }
    {   // Histoire 3, C2 : lasers sans interblocage
        B b;
        b << toGift() << pick() << go(7.f, -5.5f) << bug(1) << land() << go(8.1f, -5.5f, 0.1f) << bug(2) << go(9.8f, -5.5f, 0.1f)
          << wait(6.f);
        all.push_back({ 11, "salle aux lasers sans figer", b.s });
    }
    {   // Histoire 4, C3 : ile sans le monde qui boucle
        B b;
        b << go(-4.f, 2.f) << toGift() << pick() << go(1.4f, -5.5f) << bug(1) << land() << go(9.f, -5.f);
        all.push_back({ 12, "ile sans boucle", b.s });
    }
    {   // Histoire 4, C1 : entrer au pare-feu sans figer (on court dans la premiere presse)
        B b;
        b << toGift() << pick() << go(13.f, 0.f) << bug(2) << bug(6) << aim(16.f, 0.f) << xBelow(0.f) << bug(2) << bug(6)
          << go(-9.95f, 0.f, 0.05f);
        all.push_back({ 12, "pare-feu sans figer", b.s });
    }
    {   // Finale, C1 : le coeur par le plafond sans clipping (la cage monte jusqu'au plafond)
        B b;
        b << toGift() << pick() << go(-3.f, 0.f) << bug(1) << land() << go(-0.3f, 0.f, 0.1f);
        all.push_back({ 13, "coeur sans clipping", b.s });
    }
    {   // Finale, C2 : le conduit nord en miniature sans le monde qui boucle (on tombe dehors)
        B b;
        b << toGift() << pick() << go(-6.5f, 7.6f) << go(-6.5f, 8.4f, 0.05f) << bug(7) << aim(-6.5f, 10.f) << zBelow(0.f);
        all.push_back({ 13, "pile sans boucle", b.s });
    }
    {   // Finale, C3 : la corniche par le plafond, sans rennes (le linteau ferme le haut)
        B b;
        b << toGift() << pick() << go(5.f, 8.1f) << bug(1) << land() << go(8.f, 8.1f, 0.1f);
        all.push_back({ 13, "corniche sans rennes", b.s });
    }
    {   // Finale, C3 : sous la presse sans la figer
        B b;
        b << toGift() << pick() << go(-3.f, 8.f) << bug(3);
        b.hop(-1.2f, 8.f).hop(0.4f, 8.f).hop(2.f, 8.f).hop(3.6f, 8.f).hop(5.2f, 8.f);
        b << go(7.f, 8.1f, 0.1f) << bug(3) << go(11.4f, 8.1f, 0.1f);
        all.push_back({ 13, "pare-feu de la finale sans figer", b.s });
    }
    {   // Finale : tout livrer ne suffit pas, avec un seul bug le serveur tient (le niveau ne se termine pas)
        B b;
        finaleDeliveries(b);
        b << bug(4) << serverDown();
        all.push_back({ 13, "serveur debout avec un seul bug", b.s });
    }
    return all;
}
}
