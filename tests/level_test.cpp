// Banc de test des niveaux, sans fenetre : rejoue un scenario de commandes (marcher, sauter,
// activer un bug, ramasser, livrer) avec la vraie physique du lutin, les vrais glitchs et les
// vrais niveaux, au pas fixe du jeu (1/120 s). Un niveau passe si toutes ses cheminees sont
// livrees avant la fin du chrono, sans chute, piege, surchauffe ni bug refuse.
//
//   cmake --build build --target level_test
//   ./build/level_test            (Windows : build/Release/level_test.exe)   tous les scenarios
//   ./build/level_test 9 10       seulement ces niveaux
//   ./build/level_test -s42       autre graine (cadeaux places autrement sur la pile)
#include "boss/boss.hpp"
#include "core/contract.hpp"
#include "core/ghost.hpp"
#include "core/settings.hpp"
#include "glitches/registry.hpp"
#include "level/bonus.hpp"
#include "level/level.hpp"
#include "level/npc.hpp"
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
void playSnowStep(float) {}
void playDoorSfx(int) {}
void playGlitchSfx(int, float) {}
void updateMusic(int, float) {}
void musicRewind(float) {}
void playVoice(int) {}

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

// Fantome du record : trajectoire enregistree pendant un scenario (comme Game::recordGhost), et les
// positions exactes de chaque pas pour verifier le rejeu
struct GhostCheck {
    GhostRecorder rec;
    std::vector<std::pair<float, GhostFrame>> exact;
    GhostRun run;
};

// --- Simulation : reprend Game::stepPlaying et Game::toggleGlitch ---
struct Sim {
    World w;
    GhostCheck* ghost = nullptr;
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
        updateBonus(w);   // fichier corrompu : ramasse au contact
        in.jumpPressed = in.interact = false;   // un appui = un seul pas
        if (ghost) {
            GhostFrame f;
            f.pos = w.player.pos;
            f.facing = playerFacing();
            f.height = w.player.size.y;
            bool running = w.player.vel.x * w.player.vel.x + w.player.vel.z * w.player.vel.z > 1.f;
            f.flags = (unsigned char)((w.gravity < 0 ? kGhostInverted : 0) | (playerGrounded() ? 0 : kGhostAirborne)
                                      | (running ? kGhostRunning : 0));
            ghost->rec.record(t, f);
            ghost->exact.push_back({ t, f });
        }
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

    // Message sans argument : copie telle quelle (pas de format non litteral, -Wformat-security sous gcc)
    bool fail(const char* msg)
    {
        if (error.empty()) error = msg;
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

// bonus : scenario qui va chercher le fichier corrompu (level/bonus.hpp) au lieu de livrer les cheminees
bool run(int index, const Script& script, bool verbose, const char* blocked = nullptr, GhostCheck* ghost = nullptr,
         bool bonus = false)
{
    Sim s;
    s.start(index);
    s.ghost = ghost;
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
    if (bonus) {
        // Fichier ramasse, puis lutin pose au sol, bugs coupes : la cachette ne bloque pas et ne fait pas tomber
        bool ok = bonusTaken() && s.onGround() && s.active.empty();
        std::printf("  %s niveau %d, fichier corrompu %s : %s%s en %.1f s\n", ok ? "OK   " : "ECHEC", index, bonusName(index),
                    bonusTaken() ? "ramasse" : "pas atteint", ok ? ", lutin au sol, bugs coupes" : !bonusTaken() ? "" : ", lutin en l'air ou bug actif",
                    s.t);
        return ok;
    }
    if (!blocked && hasBonus(index) && bonusTaken()) {
        std::printf("  ECHEC niveau %d, le fichier corrompu est sur le chemin de la solution\n", index);
        return false;
    }
    int total = chimneyCount(s.w), done = chimneysDelivered(s.w);
    if (blocked) {
        std::printf("  ECHEC niveau %d, le raccourci passe (%s)\n", index, blocked);
        return false;
    }
    bool ok = done == total && (!info.finale || s.serverDown);   // finale : il faut aussi faire planter le serveur
    if (ghost) ghost->run = ghost->rec.finish(s.t);
    std::printf("  %s niveau %d \"%s\" : %d / %d cheminees%s en %.1f s (chrono %.0f s)\n", ok ? "OK   " : "ECHEC", index, info.name, done,
                total, info.finale ? (s.serverDown ? " + serveur plante" : ", serveur debout") : "", s.t, info.time);
    return ok;
}

// ---------------------------------------------------------------------------
// Scenarios : une solution par niveau (tutoriel et mode histoire)
// ---------------------------------------------------------------------------
std::vector<std::pair<int, Script>> scenarios();
// Fichiers corrompus : un scenario par niveau qui va chercher le fichier cache, puis revient au sol
std::vector<std::pair<int, Script>> bonusScenarios();
// Raccourcis qui doivent echouer (le scenario doit planter ou se bloquer avant la fin)
struct Shortcut { int index; const char* name; Script script; };
std::vector<Shortcut> shortcuts();
// Fantome du record : enregistrement sur une vraie partie, rejeu, fichier, fichiers abimes (renvoie les echecs)
int ghostTests(int& ran);
// Boss SANTA.EXE : lutin pilote (patchs puis charge), capture, bugs (fige, plafond) (renvoie les echecs)
int bossTests(int& ran);
}

int main(int argc, char** argv)
{
    SetTraceLogLevel(LOG_WARNING);
    bool verbose = false;
    std::vector<int> only;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "-v") verbose = true;
        else if (argv[i][0] == '-' && argv[i][1] == 's') SetRandomSeed((unsigned)std::atoi(argv[i] + 2));   // -s42 : autres cadeaux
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
    // Chaque fichier corrompu est atteignable (et pas sur le chemin des solutions, verifie plus haut)
    std::vector<int> proven;
    for (auto& [index, script] : bonusScenarios()) {
        if (!only.empty() && std::find(only.begin(), only.end(), index) == only.end()) continue;
        ++ran;
        bool ok = run(index, script, verbose, nullptr, nullptr, true);
        failed += !ok;
        if (ok) proven.push_back(index);
    }
    for (int i = 0; i < levelCount() && only.empty(); ++i) {
        if (!hasBonus(i) || std::find(proven.begin(), proven.end(), i) != proven.end()) continue;
        ++ran;
        ++failed;
        std::printf("  ECHEC niveau %d : fichier corrompu sans scenario qui l'atteint\n", i);
    }
    // Chaque cheminee a un indice (affiche si le joueur bloque), tutoriel compris
    for (int i = 0; i < levelCount() && only.empty(); ++i) {
        World w;
        buildLevel(w, i);
        int missing = 0;
        for (const Entity& e : w.entities) missing += e.kind == Kind::Chimney && !chimneyHint(e);
        ++ran;
        failed += missing > 0;
        std::printf("  %s niveau %d : %d cheminee(s) sans indice\n", missing ? "ECHEC" : "OK   ", i, missing);
    }
    // Lutins PNJ : poses sur un sol visible, a l'ecart des solides, pieges (toute leur course), cadeaux et depart
    if (only.empty()) {
        int bad = 0, count = 0;
        for (int i = 0; i < levelCount(); ++i) {
            World w;
            buildLevel(w, i);
            for (const Npc& n : npcs()) {
                ++count;
                Entity body;
                body.pos = { n.feet.x, n.feet.y + n.height / 2 + 0.02f, n.feet.z };
                body.size = { 0.8f, n.height, 0.8f };   // marge de 25 cm autour du sprite
                bool floor = false, clear = true;
                for (const Entity& e : w.entities) {
                    if (e.solid && e.visible && std::fabs(e.pos.y + e.size.y / 2 - n.feet.y) < 0.03f
                        && std::fabs(n.feet.x - e.pos.x) * 2 < e.size.x && std::fabs(n.feet.z - e.pos.z) * 2 < e.size.z)
                        floor = true;
                    Entity zone = e;
                    if (e.period > 0.f) {   // objet mobile : toute sa course
                        zone.pos = { e.origin.x + e.travel.x / 2, e.origin.y + e.travel.y / 2, e.origin.z + e.travel.z / 2 };
                        zone.size = { e.size.x + std::fabs(e.travel.x), e.size.y + std::fabs(e.travel.y),
                                      e.size.z + std::fabs(e.travel.z) };
                    }
                    if ((e.solid || e.kind == Kind::Hazard || e.kind == Kind::Gift || e.kind == Kind::Chimney)
                        && overlaps(body, zone))
                        clear = false;
                }
                Entity start = w.player;
                start.size = { 1.6f, 1.2f, 1.6f };
                if (overlaps(body, start)) clear = false;
                if (!floor || !clear) {
                    ++bad;
                    std::printf("  ECHEC niveau %d : PNJ (%.1f, %.1f, %.1f) %s\n", i, n.feet.x, n.feet.y, n.feet.z,
                                !floor ? "sans sol" : "dans un obstacle");
                }
            }
        }
        ++ran;
        failed += bad > 0;
        std::printf("  %s lutins PNJ : %d places, %d mal places\n", bad ? "ECHEC" : "OK   ", count, bad);
    }
    if (only.empty()) failed += ghostTests(ran);
    if (only.empty() || std::find(only.begin(), only.end(), 99) != only.end()) failed += bossTests(ran);   // 99 : boss seul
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

// Objet mobile (period > 0) de ce type et de cette periode ; nullptr s'il n'y en a pas
const Entity* moving(const Sim& s, Kind kind, float period)
{
    for (const Entity& e : s.w.entities)
        if (e.kind == kind && e.period == period) return &e;
    return nullptr;
}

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
    // Niveau 0 : controle du banc lui-meme (aucun bug). Depart dehors dans le village : entrer par la porte (x = -2)
    all.push_back({ 0, {
        go(-2.f, 9.f), go(-2.f, 5.f, 0.3f),
        toGift(), pick(), go(7.4f, -5.5f), deliver(),
        toGift(), pick(), go(0.f, 4.f), aim(1.5f, 4.f), jump(), land(), aim(3.f, 4.f), jump(), land(),
        aim(6.3f, 4.f), jump(), land(), go(6.3f, 4.f), deliver(),
    } });

    // Niveau 1 : gravite
    {
        B b;
        // C1 : cheminee au plafond
        b << toGift() << pick() << go(-2.f, -3.4f) << bug(1) << land() << deliver() << bug(1) << land();
        // C3 : pilier, marcher au plafond au-dessus puis retomber dessus ; retour par le plafond
        b << toGift() << pick() << go(2.f, -5.3f) << bug(1) << land() << go(7.6f, -5.3f, 0.1f) << bug(1) << land() << deliver()
          << bug(1) << land() << go(-8.f, 0.f) << bug(1) << land();
        // C2 : derriere le mur, par le plafond
        b << toGift() << pick() << go(2.f, 0.f) << bug(1) << land() << go(7.f, 0.f) << bug(1) << land() << go(8.7f, 0.f, 0.1f)
          << deliver();
        all.push_back({ 1, b.s });
    }

    // Niveau 2 : + clipping
    {
        B b;
        // C1 : reserve fermee, pres de la pile
        b << toGift() << pick() << go(-3.f, -0.8f) << bug(2) << go(-3.f, -4.2f, 0.1f) << bug(2) << deliver() << bug(2)
          << go(-3.f, -0.8f) << bug(2);
        // C3 : bunker, par le toit en bois (escalier de caisses, puis clipping) ; sortie par le plafond
        b << toGift() << pick() << go(3.f, 5.5f);
        b.hop(4.5f, 5.5f).hop(5.5f, 5.5f).hop(6.5f, 5.5f).hop(8.f, 5.5f);
        b << bug(2) << land() << bug(2) << deliver() << bug(1) << land() << bug(2) << land() << go(9.f, 2.5f) << bug(2)
          << bug(1) << land();
        // C2 : salle suspendue (plafond, mur, atterrir) ; sortie par le plafond
        b << toGift() << pick() << go(9.f, -2.f) << bug(1) << land() << bug(2) << go(9.f, -4.1f, 0.1f) << bug(2) << bug(1)
          << land() << deliver() << bug(1) << land() << bug(2) << go(9.f, -2.f) << bug(2) << bug(1) << land();
        all.push_back({ 2, b.s });
    }

    // Niveau 3 : + rennes (le bug reste actif : les deux ponts restent en place)
    {
        B b;
        auto east = [&] {
            b << go(-4.6f, -3.f);
            b.hop(-3.f, -3.f).hop(-1.4f, -3.f).hop(0.2f, -3.f).hop(1.8f, -3.f).hop(3.4f, -3.f).hop(6.f, -3.f);
        };
        auto west = [&] {
            b << go(6.6f, 3.f);
            b.hop(5.f, 3.f).hop(3.4f, 3.f).hop(1.8f, 3.f).hop(0.2f, 3.f).hop(-1.4f, 3.f).hop(-4.f, 3.f);
        };
        b << bug(3);
        // C1 : de l'autre cote du gouffre
        b << toGift() << pick();
        east();
        b << go(11.f, -3.6f, 0.1f) << deliver() << go(7.f, -1.f);
        west();
        // C3 : reserve fermee (clipping)
        b << toGift() << pick();
        east();
        b << go(7.f, 4.5f) << go(9.f, 7.f) << bug(2) << go(10.9f, 7.f, 0.1f) << bug(2) << deliver() << bug(2) << go(9.f, 7.f)
          << bug(2) << go(7.f, 4.5f);
        west();
        // C2 : pilier, par l'escalier du renne de la rive est
        b << toGift() << pick();
        east();
        b << go(8.2f, -7.f, 0.1f);
        b.hop(9.5f, -7.f).hop(9.5f, -5.4f).hop(9.5f, -3.8f).hop(9.5f, -2.2f).hop(9.5f, -0.6f).hop(9.3f, 1.6f);
        b << deliver();
        all.push_back({ 3, b.s });
    }

    // Niveau 4 : + textures (le banc ne voit rien : le bug compte pour la surchauffe)
    {
        B b;
        auto across = [&] {
            b << bug(4) << go(-6.5f, 0.f) << go(-1.f, 0.f) << go(-1.f, 4.f) << go(5.f, 4.f) << go(5.f, -2.f) << go(10.8f, -2.f)
              << bug(4);
        };
        auto back = [&] {
            b << bug(4) << go(9.f, -2.f) << go(5.f, -2.f) << go(5.f, 4.f) << go(-1.f, 4.f) << go(-1.f, 0.f) << go(-6.8f, 0.f)
              << bug(4);
        };
        // C1 : chemin invisible au sol
        b << toGift() << pick();
        across();
        b << go(11.9f, -4.f) << deliver();
        back();
        // C2 : chemin invisible au plafond
        b << toGift() << pick() << go(-6.5f, -4.f) << bug(1) << land() << bug(4) << go(1.f, -4.f) << go(1.f, -5.5f, 0.1f)
          << deliver() << go(1.f, -4.f) << go(-6.8f, -4.f) << bug(4) << bug(1) << land();
        // C3 : corniche, escalier de rennes
        b << toGift() << pick();
        across();
        b << go(12.3f, -7.2f) << bug(3);
        b.hop(11.f, -7.2f).hop(11.f, -5.6f).hop(11.f, -4.f).hop(11.f, -2.4f).hop(11.f, -0.8f);
        b << go(11.2f, 0.5f, 0.1f) << deliver();
        all.push_back({ 4, b.s });
    }

    // Niveau 5 : + retour en arriere
    {
        B b;
        // Sauter dans la cave, prendre un cadeau, revenir en arriere sur la rive
        auto cave = [&] { b << go(-3.f, 4.f) << wait(2.f) << go(0.5f, 4.f, 0.4f) << toGift() << pick() << bug(5) << land(); };
        // C1 : rive de depart
        cave();
        b << go(-12.f, -4.6f) << deliver();
        // C2 : cheminee flottante, livree en plein saut
        cave();
        b << go(-4.f, -1.5f) << aim(1.5f, -1.5f) << xAbove(-2.4f) << jump() << xAbove(0.f) << deliver() << bug(5) << land();
        // C3 : cheminee haute, du haut de l'escalier de rennes
        cave();
        b << bug(3) << go(-6.4f, -5.f);
        b.hop(-4.8f, -5.f).hop(-3.2f, -5.f).hop(-1.6f, -5.f).hop(0.f, -5.f).hop(1.f, -5.f);
        b << aim(6.f, -5.f) << xAbove(1.9f) << jump() << xAbove(3.5f) << deliver();
        all.push_back({ 5, b.s });
    }

    // Niveau 6 : + monde qui boucle
    {
        B b;
        // C1 : compartiment est, par l'ouverture ouest
        b << toGift() << pick() << go(-10.f, 0.f) << bug(6) << aim(-14.f, 0.f) << xAbove(0.f) << halt() << go(11.1f, 0.f, 0.1f)
          << deliver() << aim(14.f, 0.f) << xBelow(0.f) << halt() << land() << bug(6);
        // C3 : compartiment sud, a travers le mur nord (clipping + boucle)
        b << toGift() << pick() << go(-7.25f, 5.f) << go(-7.25f, 7.f, 0.05f) << bug(2) << bug(6) << aim(-7.25f, 9.5f) << zBelow(0.f)
          << halt() << bug(2) << bug(6) << deliver() << bug(2) << bug(6) << aim(-7.25f, -9.5f) << zAbove(0.f) << halt() << bug(2)
          << bug(6);
        // C2 : tomber dans le gouffre, retomber du ciel sur le pilier
        b << toGift() << pick() << go(1.f, -0.5f) << bug(6) << aim(5.f, -0.5f) << below(-2.f) << land(8.f)
          << go(5.f, 0.f, 0.1f) << deliver();
        all.push_back({ 6, b.s });
    }

    // Niveau 7 : + miniature
    {
        B b;
        auto duct = [&](float from, float to) { b << go(from, 0.f, 0.1f) << bug(7) << go(to, 0.f, 0.1f) << bug(7); };
        // C1 : derriere la cloison, par le conduit
        b << toGift() << pick();
        duct(1.f, 3.f);
        b << go(6.9f, 4.f) << deliver();
        duct(3.f, 1.f);
        // C3 : coin ferme, par la fente sous le plafond (miniature + gravite)
        b << toGift() << pick();
        duct(1.f, 3.f);
        b << go(4.f, -2.f, 0.1f) << bug(7) << bug(1) << land() << go(8.f, -5.5f, 0.1f) << bug(1) << land() << bug(7)
          << go(8.6f, -5.5f, 0.1f) << deliver() << bug(7) << bug(1) << land() << go(4.f, -2.f, 0.1f) << bug(1) << land()
          << bug(7);
        duct(3.f, 1.f);
        // C2 : armoire, escalier de rennes puis conduit a 4,2 m
        b << toGift() << pick() << go(-6.6f, -4.f) << go(-6.6f, -7.3f) << go(-8.f, -7.3f) << bug(3);
        b.hop(-8.f, -5.45f).hop(-8.f, -3.85f).hop(-8.f, -2.25f).hop(-8.f, -0.65f).hop(-8.f, 0.95f);
        b << bug(7) << go(-8.f, 3.4f, 0.1f) << deliver();
        all.push_back({ 7, b.s });
    }

    // Niveau 8 : + tout se fige
    {
        B b;
        // C1 : couloir des presses, figer deux fois a l'aller et au retour
        b << toGift() << pick() << go(-12.f, -5.5f) << go(-9.5f, -5.5f, 0.1f) << hazardUp(-6.75f, -5.5f, 1.5f) << bug(8)
          << go(-4.75f, -5.5f, 0.05f) << bug(8) << hazardUp(-2.75f, -5.5f, 1.5f) << bug(8) << go(-0.1f, -5.5f, 0.1f) << deliver()
          << go(-4.75f, -5.5f, 0.05f) << bug(8) << hazardUp(-6.75f, -5.5f, 1.5f) << bug(8) << go(-9.5f, -5.5f, 0.1f) << bug(8)
          << go(-12.f, -5.5f);
        // C2 : plateforme mobile vers l'ile, figer quand le laser est loin
        auto platformX = [](const Sim& s) { const Entity* p = moving(s, Kind::Floor, 4.f); return p ? p->pos.x : 0.f; };
        auto laserZ = [](const Sim& s) { const Entity* l = moving(s, Kind::Hazard, 3.f); return l ? l->pos.z : 0.f; };
        b << toGift() << pick() << go(3.4f, 0.f) << until("platform west", [=](const Sim& s) { return platformX(s) < 5.1f; })
          << go(5.f, 0.f) << halt()
          << until("platform east, laser far", [=](const Sim& s) { return platformX(s) > 8.85f && std::fabs(laserZ(s)) > 2.f; }, 9.f)
          << bug(8) << go(11.3f, 0.f, 0.1f) << deliver() << go(9.2f, 0.f, 0.1f) << bug(8) << halt()
          << until("platform west", [=](const Sim& s) { return platformX(s) < 5.1f; }) << go(3.f, 0.f);
        // C4 : tunnel au tapis roulant, fige avant d'entrer (le tapis s'arrete), relance une fois ressorti
        b << toGift() << pick() << go(-5.6f, 4.25f, 0.1f) << bug(8) << aim(0.f, 4.25f) << xAbove(-4.9f) << jump(0.3f) << land()
          << go(1.7f, 4.25f, 0.1f) << deliver() << go(-2.6f, 4.25f, 0.1f) << aim(-7.f, 4.25f) << xBelow(-2.8f) << jump(0.3f)
          << land() << bug(8) << go(-6.f, 4.25f);
        // C3 : ascenseur, figer en haut
        auto liftTop = [](const Sim& s) { const Entity* l = moving(s, Kind::Floor, 3.f); return l ? l->pos.y + l->size.y / 2 : 0.f; };
        b << toGift() << pick() << go(-8.f, 5.6f, 0.1f) << until("lift down", [=](const Sim& s) { return liftTop(s) < 0.05f; })
          << go(-8.f, 7.f) << until("lift up", [=](const Sim& s) { return liftTop(s) > 5.95f; }) << bug(8)
          << go(-10.3f, 7.f, 0.1f) << deliver();
        all.push_back({ 8, b.s });
    }

    // Histoire 1 : Recette
    {
        B b;
        // C4 : pilier sous le trou du plafond, ressort (Espace tenu) et clipping a travers la cage en bois
        b << toGift() << pick() << go(-11.2f, -3.2f) << bug(2) << aim(-11.2f, -4.6f) << jump(0.9f) << aim(-11.f, -6.4f)
          << above(5.1f) << land() << bug(2) << go(-11.f, -6.4f, 0.1f) << deliver() << bug(2) << aim(-11.f, -1.f)
          << zAbove(-3.f) << land() << bug(2);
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

// Fichiers corrompus (level/bonus.hpp) : chaque scenario finit au sol, tous les bugs coupes
std::vector<std::pair<int, Script>> bonusScenarios()
{
    std::vector<std::pair<int, Script>> all;
    {   // Niveau 1 : au plafond, coin nord-est derriere le grand mur (gravite)
        B b;
        b << go(2.f, 5.f) << bug(1) << land() << go(10.7f, 6.7f, 0.1f) << bug(1) << land() << go(8.f, 3.f);
        all.push_back({ 1, b.s });
    }
    {   // Niveau 2 : dans le haut du mur nord (gravite, clipping au plafond)
        B b;
        b << go(0.f, 6.f) << bug(1) << land() << bug(2) << go(0.f, 8.05f, 0.05f) << go(0.f, 6.f) << bug(2) << bug(1) << land();
        all.push_back({ 2, b.s });
    }
    {   // Niveau 3 : au-dessus du gouffre, en haut du pont de rennes du retour (rennes, saut sur place)
        B b;
        b << bug(3) << go(-4.6f, -3.f);
        b.hop(-3.f, -3.f).hop(-1.4f, -3.f).hop(0.2f, -3.f).hop(1.8f, -3.f).hop(3.4f, -3.f).hop(6.f, -3.f);
        b << go(6.6f, 3.f);
        b.hop(5.f, 3.f).hop(3.4f, 3.f).hop(1.8f, 3.f).hop(0.2f, 3.f).hop(-1.4f, 3.f);
        b << go(-1.4f, 3.4f, 0.05f) << halt() << jump(0.6f) << land();
        b.hop(-4.f, 3.f);
        b << bug(3);
        all.push_back({ 3, b.s });
    }
    {   // Niveau 4 : dalle invisible isolee, un saut au nord du chemin (textures)
        B b;
        b << bug(4) << go(-6.5f, 0.f) << go(-1.f, 0.f) << go(-1.f, 4.f) << go(1.f, 4.f, 0.1f) << halt();
        b.hop(1.f, 7.f).hop(1.f, 4.f);
        b << go(-1.f, 4.f) << go(-1.f, 0.f) << go(-6.8f, 0.f) << bug(4);
        all.push_back({ 4, b.s });
    }
    {   // Niveau 5 : en plein vide, on saute, on l'attrape, on revient en arriere
        B b;
        b << go(-5.f, -7.f) << aim(3.f, -7.f) << xAbove(-2.4f) << jump() << until("fichier", [](const Sim&) { return bonusTaken(); }, 3.f)
          << bug(5) << halt() << land();
        all.push_back({ 5, b.s });
    }
    {   // Niveau 6 : dans le ciel de la partie est (tomber dans le gouffre, le monde boucle)
        B b;
        b << go(1.f, -1.6f) << bug(6) << aim(3.f, -1.6f) << below(-1.5f) << aim(3.f, -2.9f)
          << until("fichier", [](const Sim&) { return bonusTaken(); }, 5.f) << land(8.f) << bug(6);
        all.push_back({ 6, b.s });
    }
    {   // Niveau 7 : sur la baie du coin ferme, sous le plafond (miniature + gravite)
        B b;
        b << go(1.f, 0.f, 0.1f) << bug(7) << go(3.f, 0.f, 0.1f) << bug(7);
        b << go(4.f, -2.f, 0.1f) << bug(7) << bug(1) << land() << go(10.5f, -3.1f, 0.05f) << go(4.f, -2.f, 0.1f) << bug(1) << land()
          << bug(7);
        all.push_back({ 7, b.s });
    }
    {   // Niveau 8 : sur le toit du tunnel du tapis (gravite : plafond, puis retomber dessus)
        B b;
        b << go(-6.f, 1.5f) << go(2.f, 1.5f, 0.1f) << bug(1) << land() << go(2.f, 4.25f, 0.05f) << halt() << bug(1) << land()
          << go(2.f, 1.f) << land();
        all.push_back({ 8, b.s });
    }
    {   // Histoire 1 : sur le toit, a cote du trou du plafond (gravite, coupee en plein vol)
        B b;
        b << bug(3) << go(-6.4f, 0.f);
        b.hop(-4.8f, 0.f).hop(-3.2f, 0.f).hop(-1.6f, 0.f).hop(0.f, 0.f).hop(1.6f, 0.f).hop(5.5f, 0.f);
        b << bug(3) << go(8.f, 4.f) << bug(1) << until("vers le trou", [](const Sim& s) { return s.w.player.pos.y > 7.f; }) << bug(1) << aim(11.2f, 5.f) << land() << go(11.f, 5.f, 0.1f)
          << go(8.f, 4.f) << land();
        all.push_back({ 9, b.s });
    }
    {   // Histoire 2 : sous la bonde du puits (miniature, puis retour en arriere)
        B b;
        b << go(-3.f, 3.3f) << bug(7) << wait(1.f) << go(-3.f, 4.f, 0.1f) << below(-2.f) << aim(-3.8f, 4.8f)
          << until("fichier", [](const Sim&) { return bonusTaken(); }, 3.f) << bug(5) << land() << halt() << go(-3.f, 2.f) << bug(7);
        all.push_back({ 10, b.s });
    }
    {   // Histoire 3 : sous le plafond de la halle aux lasers (figer, gravite)
        B b;
        b << go(4.f, 0.f) << go(6.f, 4.f) << lasersCentered(2.5f) << bug(8) << bug(1) << land() << go(6.f, 6.f, 0.1f) << go(6.f, 4.f, 0.1f)
          << bug(1) << land() << bug(8);
        all.push_back({ 11, b.s });
    }
    {   // Histoire 4 : sur l'ile invisible (gravite, boucle, textures, puis gravite coupee en plein vol)
        B b;
        b << go(1.4f, -5.5f) << bug(1) << land() << bug(6) << bug(4) << go(9.f, -5.f) << bug(4) << aim(12.5f, -5.5f)
          << until("au-dessus de l'ile", [](const Sim& s) { return s.w.player.pos.y > 9.8f; }) << bug(1) << aim(9.5f, -5.5f) << land() << go(9.5f, -5.5f, 0.1f) << aim(6.5f, -5.5f) << xBelow(7.f) << aim(7.f, 0.f) << zAbove(-2.5f)
          << land(8.f) << bug(6);
        all.push_back({ 12, b.s });
    }
    {   // Finale : derriere le conduit nord, dans le vide (miniature, puis retour en arriere)
        B b;
        b << go(-6.5f, 6.5f) << bug(7) << wait(1.f) << aim(-6.5f, 11.f)
          << until("fichier", [](const Sim&) { return bonusTaken(); }, 4.f) << bug(5) << halt() << land() << go(-6.5f, 6.f) << bug(7);
        all.push_back({ 13, b.s });
    }
    return all;
}

std::vector<Shortcut> shortcuts()
{
    std::vector<Shortcut> all;
    // --- Tutoriel : chaque nouveau bug est indispensable ---
    {   // Niveau 1, C1 : la cheminee du plafond hors de portee d'un saut
        B b;
        Action leap{ "jump", [](Sim& s, Bot& bot) { s.in.jumpPressed = true; bot.jumpHold = 1.f; return true; },
                     [](Sim&, Bot&) { return true; } };   // saut maximal, sans attendre
        b << toGift() << pick() << go(-2.f, -3.4f) << leap << above(0.5f)
          << until("apex", [](const Sim& s) { return s.w.player.vel.y <= 0.f; }) << deliver();
        all.push_back({ 1, "plafond sans gravite", b.s });
    }
    {   // Niveau 1, C2 : le mur de 5,8 m ne se saute pas
        B b;
        b << toGift() << pick() << go(3.f, 0.f) << aim(8.7f, 0.f) << jump() << land() << go(8.7f, 0.f);
        all.push_back({ 1, "mur sans gravite", b.s });
    }
    {   // Niveau 2, C1 : reserve sans clipping
        B b;
        b << toGift() << pick() << go(-3.f, -0.8f) << go(-3.f, -4.2f);
        all.push_back({ 2, "reserve sans clipping", b.s });
    }
    {   // Niveau 2, C3 : du toit du bunker, la cheminee est hors de portee
        B b;
        b << toGift() << pick() << go(3.f, 5.5f);
        b.hop(4.5f, 5.5f).hop(5.5f, 5.5f).hop(6.5f, 5.5f).hop(8.f, 5.5f);
        b << go(8.6f, 5.5f, 0.1f) << deliver();
        all.push_back({ 2, "bunker sans clipping", b.s });
    }
    {   // Niveau 3, C1 : gouffre sans rennes
        B b;
        b << toGift() << pick() << go(-7.f, 0.f) << aim(8.f, 0.f) << xAbove(-1.75f) << jump(1.f) << land();
        all.push_back({ 3, "gouffre sans rennes", b.s });
    }
    {   // Niveau 5 : on ne ressort pas de la cave sans retour en arriere
        B b;
        b << go(0.5f, 4.f, 0.4f) << toGift() << pick() << go(-3.f, 4.f);
        all.push_back({ 5, "cave sans retour en arriere", b.s });
    }
    {   // Niveau 6, C1 : le compartiment est ne s'ouvre pas cote piece, meme en clipping
        B b;
        b << toGift() << pick() << go(7.f, 4.f) << go(7.f, 0.f) << bug(2) << go(11.1f, 0.f);
        all.push_back({ 6, "compartiment est sans boucle", b.s });
    }
    {   // Niveau 6, C2 : le gouffre sans boucle fait sortir du niveau
        B b;
        b << toGift() << pick() << go(1.f, -0.5f) << aim(5.f, -0.5f) << below(-2.f) << land(8.f);
        all.push_back({ 6, "gouffre sans boucle", b.s });
    }
    {   // Niveau 7, C1 : conduit trop bas pour un lutin normal
        B b;
        b << toGift() << pick() << go(1.f, 0.f) << go(3.f, 0.f);
        all.push_back({ 7, "conduit sans miniature", b.s });
    }
    {   // Niveau 8, C1 : presses trop rapides
        B b;
        b << toGift() << pick() << go(-12.f, -5.5f) << go(-0.1f, -5.5f);
        all.push_back({ 8, "presses sans figer", b.s });
    }
    {   // Niveau 8, C4 : le tapis roulant non fige ramene le lutin dans la fosse
        B b;
        b << toGift() << pick() << go(-5.6f, 4.25f, 0.1f) << aim(0.f, 4.25f) << xAbove(-4.9f) << jump(0.3f) << land()
          << go(1.7f, 4.25f, 0.1f) << deliver();
        all.push_back({ 8, "tapis sans figer", b.s });
    }
    {   // Niveau 8, C4 : tapis non fige, on ne le remonte pas en sautillant (le saut garde l'elan du tapis)
        B b;
        b << toGift() << pick() << go(-5.6f, 4.25f, 0.1f) << aim(3.f, 4.25f) << xAbove(-4.9f) << jump(0.3f);
        for (int i = 0; i < 12; ++i) b << jump(0.3f) << land();
        b << go(1.7f, 4.25f, 0.1f) << deliver();
        all.push_back({ 8, "tapis en sautillant", b.s });
    }
    // Niveau 8, C2 (ile au laser) et C3 (ascenseur) : PAS de raccourci, ils passent sans figer.
    // Ile : plateforme, livrer, remonter sur la plateforme avant le passage du laser (entre deux
    // passages, 1,5 s). Ascenseur : sauter sur la corniche a son passage en haut.
    {   // Histoire 1, C2 : sauter du haut de l'escalier au bloc sans la marche invisible
        B b;
        b << toGift() << pick() << bug(3) << go(-6.4f, 0.f);
        b.hop(-4.8f, 0.f).hop(-3.2f, 0.f).hop(-1.6f, 0.f).hop(0.f, 0.f).hop(1.6f, 0.f).hop(5.5f, 0.f);
        b << go(12.f, -3.f);
        b.hop(12.f, -1.f).hop(12.f, 0.6f).hop(12.f, 2.2f).hop(12.f, 3.8f).hop(12.f, 5.4f);
        b << go(12.f, 5.7f, 0.1f) << go(11.6f, 5.7f, 0.05f) << aim(5.9f, 5.7f) << jump(0.6f) << land() << above(5.f);
        all.push_back({ 9, "bloc sans marche invisible", b.s });
    }
    // Histoire 1, C4 : sur le pilier (au sol, pieds au-dessus de 4,9 m)
    auto onPillar = [] { return until("sur le pilier", [](const Sim& s) { return feet(s) > 4.9f && s.onGround(); }); };
    {   // Histoire 1, C4 : rebond sans Espace tenu, trop court pour le pilier de 5 m
        B b;
        b << toGift() << pick() << go(-11.2f, -3.2f) << bug(2) << aim(-11.2f, -4.6f) << jump(0.2f) << aim(-11.f, -6.4f)
          << onPillar();
        all.push_back({ 9, "pilier sans tenir Espace", b.s });
    }
    {   // Histoire 1, C4 : ressort fige (interblocage), il ne renvoie plus
        B b;
        b << toGift() << pick() << go(-11.2f, -3.2f) << bug(8) << aim(-11.2f, -4.6f) << jump(0.9f) << aim(-11.f, -6.4f)
          << onPillar();
        all.push_back({ 9, "pilier avec ressort fige", b.s });
    }
    // Histoire 1, C4 : par le plafond (gravite), retomber dans la cage depuis le bord du trou
    {   // en courant du bord est du trou, gravite remise au-dessus du vide
        B b;
        b << toGift() << pick() << go(-5.f, -6.8f) << bug(1) << land() << go(-5.6f, -6.8f, 0.1f) << aim(-12.f, -6.8f)
          << xBelow(-6.3f) << bug(1) << onPillar();
        all.push_back({ 9, "pilier par le plafond (bord est)", b.s });
    }
    {   // en sautant du bord est du trou, gravite remise au sommet du saut
        B b;
        b << toGift() << pick() << go(-5.f, -6.8f) << bug(1) << land() << go(-5.4f, -6.8f, 0.1f) << aim(-12.f, -6.8f)
          << xBelow(-5.9f) << jump(0.1f) << xBelow(-8.f) << bug(1) << onPillar();
        all.push_back({ 9, "pilier par le plafond (saut)", b.s });
    }
    {   // en courant du bord sud du trou
        B b;
        b << toGift() << pick() << go(-11.5f, -0.5f) << bug(1) << land() << go(-11.5f, -1.1f, 0.1f) << aim(-11.5f, -7.f)
          << zBelow(-1.8f) << bug(1) << onPillar();
        all.push_back({ 9, "pilier par le plafond (bord sud)", b.s });
    }
    {   // Histoire 1, C4 : la cage en bois arrete le lutin sans clipping
        B b;
        b << toGift() << pick() << go(-11.2f, -3.2f) << aim(-11.2f, -4.6f) << jump(0.9f) << aim(-11.f, -6.4f) << onPillar();
        all.push_back({ 9, "cage du pilier sans clipping", b.s });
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

// ---------------------------------------------------------------------------
// Fantome du record (core/ghost.hpp)
// ---------------------------------------------------------------------------
namespace {
bool report(bool ok, const char* what, const std::string& detail)
{
    std::printf("  %s fantome : %s%s%s\n", ok ? "OK   " : "ECHEC", what, detail.empty() ? "" : " : ", detail.c_str());
    return ok;
}

float distance(Vec3 a, Vec3 b)
{
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
}

bool sameRun(const GhostRun& a, const GhostRun& b)
{
    if (a.time != b.time || a.frames.size() != b.frames.size()) return false;
    for (size_t i = 0; i < a.frames.size(); ++i) {
        const GhostFrame& f = a.frames[i];
        const GhostFrame& g = b.frames[i];
        if (f.pos.x != g.pos.x || f.pos.y != g.pos.y || f.pos.z != g.pos.z || f.facing != g.facing
            || f.height != g.height || f.flags != g.flags)
            return false;
    }
    return true;
}

std::vector<unsigned char> readAll(const char* path)
{
    std::vector<unsigned char> b;
    FILE* f = std::fopen(path, "rb");
    if (!f) return b;
    int c;
    while ((c = std::fgetc(f)) != EOF) b.push_back((unsigned char)c);
    std::fclose(f);
    return b;
}

void writeAll(const char* path, const std::vector<unsigned char>& b)
{
    FILE* f = std::fopen(path, "wb");
    if (!f) return;
    if (!b.empty()) std::fwrite(b.data(), 1, b.size(), f);
    std::fclose(f);
}

int ghostTests(int& ran)
{
    int failed = 0;
    auto check = [&](bool ok, const char* what, const std::string& detail) {
        ++ran;
        failed += !report(ok, what, detail);
    };

    // 1. Enregistrement pendant la vraie solution du niveau 1 (gravite inversee)
    GhostCheck g;
    bool solved = false;
    for (auto& [index, script] : scenarios())
        if (index == 1) { solved = run(index, script, false, nullptr, &g); break; }
    const GhostRun& rec = g.run;
    bool inverted = false, upright = false, airborne = false, running = false;
    for (const GhostFrame& f : rec.frames) {
        ((f.flags & kGhostInverted) ? inverted : upright) = true;
        airborne = airborne || (f.flags & kGhostAirborne);
        running = running || (f.flags & kGhostRunning);
    }
    size_t want = (size_t)(rec.time * kGhostRate + 1e-3f) + 1;   // un echantillon par 1 / 30 s, instant 0 compris
    check(solved && !rec.empty() && rec.frames.size() + 1 >= want && rec.frames.size() <= want + 1 && inverted && upright
              && airborne && running,
          "enregistrement (niveau 1)",
          TextFormat("%d echantillons pour %.2f s, a l'envers %d, debout %d, saut %d, course %d", (int)rec.frames.size(), rec.time,
                     inverted, upright, airborne, running));

    // 2. Rejeu : a chaque pas, la position interpolee colle a la vraie. Ecart max : un atterrissage ou un
    // plafond heurte entre deux echantillons (angle coupe, au plus quelques cm) ; sens : la gravite qui
    // s'inverse entre deux echantillons (au plus 2 pas de 1/120 s par bascule)
    float worst = 0.f, sum = 0.f;
    int flagMiss = 0, flips = 0;
    for (size_t i = 0; i < g.exact.size(); ++i) {
        const auto& [t, real] = g.exact[i];
        GhostSample s = ghostAt(rec, t);
        float d = distance(s.frame.pos, real.pos);
        worst = std::max(worst, d);
        sum += d;
        flagMiss += (s.frame.flags & kGhostInverted) != (real.flags & kGhostInverted);
        flips += i > 0 && (real.flags & kGhostInverted) != (g.exact[i - 1].second.flags & kGhostInverted);
    }
    float mean = g.exact.empty() ? 1.f : sum / g.exact.size();
    GhostSample end = ghostAt(rec, rec.duration() + kGhostFadeOut * 0.5f), gone = ghostAt(rec, rec.duration() + kGhostFadeOut);
    GhostSample mid = ghostAt(rec, rec.duration() * 0.5f);
    check(worst < 0.25f && mean < 0.01f && flagMiss <= 2 * flips && mid.fade == 1.f && std::fabs(end.fade - 0.5f) < 0.01f
              && gone.fade == 0.f,
          "rejeu au chrono",
          TextFormat("ecart moyen %.4f m (max %.3f), sens faux sur %d pas pour %d bascules, fondu final %.2f puis %.2f", mean, worst,
                     flagMiss, flips, end.fade, gone.fade));

    // 3. Teleportation (plantage, monde qui boucle) : saut net, pas de glissade a travers le niveau
    GhostRun jump;
    jump.time = 1.f;
    GhostFrame a, b;
    a.pos = { 0.f, 1.f, 0.f };
    b.pos = { 10.f, 1.f, 0.f };
    jump.frames = { a, a, b, b };
    float x1 = ghostAt(jump, 1.4f / kGhostRate).frame.pos.x, x2 = ghostAt(jump, 1.6f / kGhostRate).frame.pos.x;
    float x3 = ghostAt(jump, 0.5f / kGhostRate).frame.pos.x;
    check(x1 == 0.f && x2 == 10.f && x3 == 0.f, "teleportation sans glissade", TextFormat("x %.2f puis %.2f", x1, x2));

    // 4. Fichier : aller-retour identique ; absent ou abime = pas de fantome (et rien d'ecrase)
    const char* path = "ghost_test.dat";
    GhostRun back;
    bool saved = saveGhostFile(path, 1, rec), loaded = loadGhostFile(path, 1, back);
    std::vector<unsigned char> good = readAll(path);
    check(saved && loaded && sameRun(rec, back), "fichier (aller-retour)", TextFormat("%d octets", (int)good.size()));

    int accepted = 0;
    SetTraceLogLevel(LOG_ERROR);   // les fichiers abimes sont signales par un avertissement chacun : attendu ici
    auto rejects = [&](const char* why, const std::vector<unsigned char>& bytes, int level) {
        writeAll(path, bytes);
        GhostRun out = jump;
        if (loadGhostFile(path, level, out) || !sameRun(out, jump)) {
            ++accepted;
            std::printf("    accepte a tort : %s\n", why);
        }
    };
    if (good.size() > 40) {
        auto bad = good;
        bad[0] = 'X';
        rejects("signature", bad, 1);
        bad = good;
        bad[4] = 99;
        rejects("version", bad, 1);
        rejects("autre niveau", good, 2);
        rejects("coupe", std::vector<unsigned char>(good.begin(), good.end() - 1), 1);
        rejects("en-tete seul", std::vector<unsigned char>(good.begin(), good.begin() + 24), 1);
        bad = good;
        bad.push_back(0);
        rejects("octet en trop", bad, 1);
        bad = good;
        for (int i = 0; i < 4; ++i) bad[24 + i] = 0xFF;   // x du premier echantillon : nan
        rejects("nan", bad, 1);
        bad = good;
        for (int i = 0; i < 4; ++i) bad[20 + i] = 0xFF;   // nombre d'echantillons enorme
        rejects("nombre enorme", bad, 1);
        rejects("vide", {}, 1);
        rejects("texte", { 'b', 'e', 's', 't', '1', ' ', '4', '2' }, 1);
    }
    std::remove(path);
    GhostRun out;
    bool missing = !loadGhostFile(path, 1, out) && out.frames.empty();
    SetTraceLogLevel(LOG_WARNING);
    setSettingsReadOnly(true);   // mode capture : aucun fichier fantome ecrit
    bool readOnly = !saveGhost(1, rec);
    setSettingsReadOnly(false);
    check(good.size() > 40 && accepted == 0 && missing && readOnly, "fichiers absents ou abimes ignores",
          TextFormat("%d accepte(s) a tort", accepted));

    // 5. ghost<N>.dat va avec le record de settings.cfg (au centieme pres) : sans ce record (settings.cfg
    // efface ou remplace), fantome perime ignore. Deux derniers emplacements ; un vrai fichier de joueur y
    // est remis apres le test
    const int kept = Settings::kMaxSavedLevels - 2, stale = Settings::kMaxSavedLevels - 1;
    const std::string keptPath = "ghost" + std::to_string(kept) + ".dat", stalePath = "ghost" + std::to_string(stale) + ".dat";
    const std::vector<unsigned char> keptOld = readAll(keptPath.c_str()), staleOld = readAll(stalePath.c_str());
    bool written = saveGhostFile(keptPath.c_str(), kept, rec) && saveGhostFile(stalePath.c_str(), stale, rec);
    settings().bestTime[kept] = std::round(rec.time * 100.f) / 100.f;   // relu de settings.cfg (%.2f)
    settings().bestTime[stale] = 0.f;
    SetTraceLogLevel(LOG_ERROR);   // le fantome perime est signale par un avertissement : attendu ici
    bool keptOk = bestGhost(kept) != nullptr, staleOk = bestGhost(stale) == nullptr;
    SetTraceLogLevel(LOG_WARNING);
    std::remove(keptPath.c_str());
    std::remove(stalePath.c_str());
    if (!keptOld.empty()) writeAll(keptPath.c_str(), keptOld);
    if (!staleOld.empty()) writeAll(stalePath.c_str(), staleOld);
    settings().bestTime[kept] = 0.f;
    check(written && keptOk && staleOk, "fantome du disque lie au record", TextFormat("garde %d, perime ignore %d", keptOk, staleOk));

    // 6. Fantome d'une ancienne version du niveau (il ne part pas du depart actuel) : ignore au debut du niveau
    keepGhost(kept, rec);
    const Vec3 start = rec.frames.front().pos;
    dropStaleGhost(kept, start);
    bool sameKept = bestGhost(kept) != nullptr;
    SetTraceLogLevel(LOG_ERROR);   // avertissement attendu
    dropStaleGhost(kept, { start.x + 5.f, start.y, start.z });
    SetTraceLogLevel(LOG_WARNING);
    bool movedDropped = bestGhost(kept) == nullptr;
    check(sameKept && movedDropped, "fantome d'un niveau modifie ignore", TextFormat("garde %d, ignore %d", sameKept, movedDropped));
    return failed;
}

int bossTests(int& ran)
{
    int failed = 0;
    auto check = [&](bool ok, const char* what, const std::string& detail) {
        ++ran;
        failed += !report(ok, what, detail);
    };
    const int finale = levelCount() - 1;
    auto dist2 = [](Vec3 a, Vector3 b) { return (a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z); };
    // Le lutin court vers (x, z) ; renvoie true s'il a ete renvoye au depart (attrape)
    auto step = [&](World& w, float tx, float tz, bool move) {
        PlayerInput in;
        if (move) {
            in.camYaw = std::atan2(tx - w.player.pos.x, tz - w.player.pos.z);
            in.fwd = 1.f;
        }
        Vector3 before = bossState().santa;
        updatePlayer(w, kDt, in);
        bossUpdate(w, kDt);
        Vector3 after = bossState().santa;   // capture : il repart d'un coup devant son ecran
        float dx = after.x - before.x, dz = after.z - before.z;
        return dx * dx + dz * dz > 4.f;
    };
    auto start = [&](World& w) {
        w = World{};
        buildLevel(w, finale);
        bossStart(w);
        for (int i = 0; i < (int)(30.f / kDt) && !bossState().fighting; ++i) step(w, 0.f, 0.f, false);   // intro
        return bossState().fighting;
    };

    // 1. Partie complete : un patch, puis on fonce sur lui (en evitant de se faire attraper sans patch)
    {
        World w;
        bool intro = start(w);
        int caught = 0, steps = 0;
        float t = 0.f;
        for (; t < 120.f && !bossDone(); t += kDt, ++steps) {
            BossState b = bossState();
            float tx = b.santa.x, tz = b.santa.z;
            if (b.fighting && !w.carryingGift && !b.patches.empty()) {
                Vector3 best = b.patches[0];
                for (const Vector3& p : b.patches) if (dist2(w.player.pos, p) < dist2(w.player.pos, best)) best = p;
                tx = best.x;
                tz = best.z;
                // SANTA.EXE trop pres : on s'ecarte de lui
                float sx = w.player.pos.x - b.santa.x, sz = w.player.pos.z - b.santa.z, d = std::sqrt(sx * sx + sz * sz);
                if (d < 3.f && d > 0.01f) { tx = w.player.pos.x + sx / d * 4.f + (tx - w.player.pos.x) * 0.3f;
                                            tz = w.player.pos.z + sz / d * 4.f + (tz - w.player.pos.z) * 0.3f; }
            }
            caught += step(w, tx, tz, b.fighting);
        }
        check(intro && bossDone() && bossState().hits == 3, "boss : partie complete (3 patchs, dissous, fin)",
              TextFormat("intro %d, 3 patchs %d, fin %d en %.0f s, attrape %d fois", intro, bossState().hits == 3,
                         bossDone(), t, caught));
    }
    // 2. Le lutin ne bouge pas : SANTA.EXE l'attrape, retour au depart, puis pas de capture en boucle
    {
        World w;
        start(w);
        int caught = 0;
        float first = -1.f;
        for (float t = 0.f; t < 30.f; t += kDt)
            if (step(w, 0.f, 0.f, false)) { ++caught; if (first < 0.f) first = t; }
        check(caught >= 1 && caught <= 4, "boss : capture sans patch, retour au depart",
              TextFormat("premiere capture a %.1f s, %d captures en 30 s", first, caught));
    }
    // 3. Tout se fige : il ne bouge plus
    {
        World w;
        start(w);
        for (float t = 0.f; t < 1.f; t += kDt) step(w, 0.f, 0.f, false);
        w.frozen = true;
        Vector3 a = bossState().santa;
        for (float t = 0.f; t < 3.f; t += kDt) step(w, 0.f, 0.f, false);
        Vector3 b = bossState().santa;
        float moved = std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
        check(moved < 0.01f, "boss : fige par THREAD_DEADLOCK", TextFormat("deplacement %.2f m en 3 s", moved));
    }
    // 4. Gravite inversee : au plafond, il ne l'atteint pas
    {
        World w;
        start(w);
        w.gravity = -std::fabs(w.gravity);
        int caught = 0;
        for (float t = 0.f; t < 20.f; t += kDt) caught += step(w, 0.f, 0.f, false);
        check(caught == 0, "boss : hors d'atteinte au plafond", TextFormat("%d captures en 20 s, lutin a %.1f m",
                                                                         caught, w.player.pos.y));
    }
    // 5. Miniature par le conduit sud : le lutin sort de la salle (game.cpp le ramene alors au depart)
    {
        World w;
        start(w);
        auto bugs = makeGlitches();
        bugs[6]->start(w);   // touche 7 : SCALE_NOT_FOUND
        bool out = false;
        float t = 0.f;
        for (; t < 40.f && !out; t += kDt) {
            bool lined = std::fabs(w.player.pos.x + 6.5f) < 0.15f && w.player.pos.z > 6.f;
            step(w, -6.5f, lined ? 14.f : 7.f, true);
            out = isOutOfLevel(w);
        }
        bugs[6]->stop(w);
        check(out, "boss : miniature par un conduit, sortie de la salle", TextFormat("sorti %d en %.1f s", out, t));
    }
    return failed;
}
}
