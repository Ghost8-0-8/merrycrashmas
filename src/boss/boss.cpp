#include "boss/boss.hpp"
#include "core/particles.hpp"
#include "core/settings.hpp"
#include "glitches/screen_glitch.hpp"
#include "level/level.hpp"
#include "player/player.hpp"
#include "ui/ui.hpp"
#include "raylib.h"
#include <algorithm>
#include <cmath>
#include <vector>

// Boss final (Tache 3) : apres l'ecran bleu de la finale, naughty_list.sys (le pilote fautif de l'ecran
// bleu) prend le controle du serveur central. Il ouvre une cheminee a la fois : chaque cadeau livre
// dedans installe un correctif et lui retire un point de vie. Il se defend avec des presses qui tombent
// du plafond la ou se trouve le lutin (zone rayee au sol avant l'impact) et, des la 2e manche, un
// pare-feu : laser bas qui balaie toute la salle, a sauter (ou a eviter sur une baie serveur).
// Touche : retour au depart, le cadeau porte retourne sur la pile ; les livraisons faites restent.
//
// Tout passe par le World : presses et pare-feu sont des Kind::Hazard deplaces ici et dessines par
// drawLevel, les cheminees sont de vraies cheminees (livrees par updatePlayer, touche E). Game ne teste
// pas les pieges et ne met pas a jour les particules en etat Boss : c'est fait ici.
// Jamais bloquant : etat sain au debut (bugs neutralises), un cadeau toujours disponible, cheminees au
// sol ou sur une baie de 1 m, et au bout de kSafetyTime le serveur abandonne (victoire).
// F5 : passe le combat (touche de debug, comme dans les niveaux).
namespace {
// --- Reglages du combat ---
constexpr int kMaxHp = 5;                 // livraisons pour gagner
constexpr float kIntroTime = 3.5f;        // s : le serveur se reveille, sans attaque
constexpr float kHurtTime = 1.6f;         // s de repit apres une livraison (l'ecran geant vacille)
constexpr float kDeathTime = 3.5f;        // s d'agonie avant l'ecran de victoire
constexpr float kSafetyTime = 180.f;      // s : au-dela, le serveur abandonne et le joueur gagne
constexpr float kInvulnerable = 1.5f;     // s sans degat apres un retour au depart
constexpr float kFirstPress = 1.f;        // s avant la premiere presse d'une manche
constexpr float kFirstLaser = 2.f;        // s au plus avant le premier pare-feu d'une manche
constexpr float kHitShrink = 0.1f;        // m de tolerance au contact d'un piege (comme touchesHazard)
constexpr int kTag = 9100;                // Entity::model des baies, pieges et corps de cheminee du boss
// Modeles speciaux de level.cpp gardes dans l'arene : foyer (decor) et ecran geant
constexpr int kFireplaceModel = -1, kScreenModel = -2;

// Presses : colonne d'acier de la hauteur de la salle, qui tombe la ou est le lutin
constexpr float kPressSize = 2.2f;        // m de cote
constexpr float kPressLift = 3.5f;        // m au-dessus de l'impact pendant l'avertissement (visible dans le cadre)
constexpr float kPressFall = 0.15f;       // s de chute
constexpr float kPressDown = 0.6f;        // s au sol (dangereuse en chute et au sol)
constexpr float kPressRise = 0.8f;        // s de remontee (inoffensive)
constexpr float kPressMaxStop = 4.5f;     // m : elle s'arrete sur ce qui depasse moins que ca du sol
constexpr float kPressLead = 0.8f;        // 2e presse : la ou le lutin sera a l'impact, a 80 %
constexpr float kPressSpread = 3.f;       // m : 3e presse, a cote du lutin
constexpr int kMaxPresses = 5;

// Pare-feu : laser bas qui balaie toute la salle
constexpr float kLaserHeight = 0.65f;     // m (saut du lutin : 1,4 m ; baies : 1 m)
constexpr float kLaserThick = 0.3f;
constexpr float kLaserShrink = 0.2f;      // m de tolerance au contact : sauter 0,1 s trop tard passe encore
constexpr float kLaserCharge = 1.2f;      // s : il sort du sol au bord de la salle (inoffensif)
constexpr float kLaserEdge = 0.2f;        // m : depart et arrivee, depuis les murs

// Manches : une par point de vie perdu, de plus en plus dures
struct Round {
    float pressEvery, pressWarn;   // s entre deux salves, s d'avertissement avant la chute
    int presses;                   // presses par salve : sur le lutin, la ou il va, a cote
    float laserEvery, laserSpeed;  // s entre deux pare-feux (0 : aucun), m/s
    const char* name;              // affiche sous la barre de vie
};
const Round kRounds[kMaxHp] = {
    { 2.6f, 1.1f, 1, 0.f, 0.f, "Analyse du lutin..." },
    { 2.4f, 1.0f, 1, 7.f, 5.5f, "Pare-feu active" },
    { 2.2f, 1.0f, 2, 6.5f, 6.f, "Presses en rafale" },
    { 2.0f, 0.95f, 2, 6.f, 6.5f, "Pare-feu renforce" },
    { 1.8f, 0.9f, 3, 5.5f, 7.f, "Derniere ligne de defense" },
};

// Arene : positions en fraction de l'interieur de la salle (u : x min -> x max, v : z min -> z max),
// valables quelle que soit la taille de la finale. Baies serveur de 1 m (refuge contre le pare-feu).
constexpr float kRackHeight = 1.f;
struct Rack { float u, v, size; };
const Rack kRacks[] = { { 0.5f, 0.5f, 3.2f }, { 0.72f, 0.22f, 2.4f }, { 0.72f, 0.78f, 2.4f } };
constexpr int kRackCount = (int)(sizeof(kRacks) / sizeof(kRacks[0]));
// Cheminees, dans l'ordre des manches ; rack : baie sous la cheminee (-1 : au sol)
struct PortSpot { float u, v; int rack; };
const PortSpot kPorts[kMaxHp] = {
    { 0.40f, 0.80f, -1 }, { 0.90f, 0.50f, -1 }, { 0.72f, 0.22f, 1 }, { 0.30f, 0.25f, -1 }, { 0.50f, 0.50f, 0 },
};
const Vec3 kPortSize = { 1.f, 2.f, 1.f };
constexpr int kChimneyVariants = 5;       // modeles de sprite de cheminee (level.cpp)
constexpr int kGiftVariants = 24;         // modeles de cadeau (level.cpp)

// Couleurs du HUD et des effets
const Color kBossBlue = { 90, 150, 255, 255 };
const Color kBossRed = { 230, 50, 70, 255 };
const Color kHitRed = { 255, 40, 40, 255 };
const Color kWarnRed = { 255, 95, 95, 255 };     // texte d'alerte (plus clair que le flash, sur bandeau sombre)
const Color kPatchGold = { 255, 205, 60, 255 };
const Color kPanel = { 10, 14, 30, 220 };

enum class Phase { Off, Intro, Fight, Hurt, Dying, Done };

struct Press {
    Vec3 at;               // centre de l'impact (y : dessus de ce qui l'arrete)
    float warn = 1.f;      // s d'avertissement
    float t = 0.f;         // s depuis l'apparition
    float raise = 1.f;     // 1 en haut, 0 a l'impact
    bool retract = false;  // annulee : remonte sans danger
    bool slammed = false;
    bool armed = false;    // dangereuse cette image
    bool dead = false;
};
struct Laser {
    bool alongX = true;    // balaie selon x (plan en travers de la salle) ou selon z
    float from = 0.f, to = 0.f, speed = 5.f;
    float t = 0.f;
    float pos = 0.f, height = 0.f;
    bool armed = false, dead = false;
};

struct State {
    Phase phase = Phase::Off;
    float phaseTime = 0.f;
    float elapsed = 0.f;       // s depuis le debut du combat
    int hp = kMaxHp;
    float shownHp = 0.f;       // barre de vie : se remplit au reveil, se vide en douceur
    float pressTimer = 0.f, laserTimer = 0.f;
    bool laserAlongX = true, laserFlip = false;
    float invulnerable = 0.f;
    int playerHits = 0;
    bool portOpen = false;
    Vec3 portPos;
    float beacon = 0.f, deathFx = 0.f;
    int deathBursts = 0;
    float flash = 0.f;
    Color flashColor = WHITE;
    float hitText = 0.f;
    bool gaveUp = false;       // securite de temps
    bool done = false;
    Vec3 start, roomMin, roomMax, screen;
    float startFeet = 0.f;
    bool rackPlaced[kRackCount] = {};
    std::vector<Press> presses;
    std::vector<Laser> lasers;
};
State S;

Vector3 toV(Vec3 v) { return { v.x, v.y, v.z }; }

bool overlap(const Entity& a, const Entity& b, float shrink = 0.f)
{
    return std::fabs(a.pos.x - b.pos.x) * 2 < a.size.x + b.size.x - shrink
        && std::fabs(a.pos.y - b.pos.y) * 2 < a.size.y + b.size.y - shrink
        && std::fabs(a.pos.z - b.pos.z) * 2 < a.size.z + b.size.z - shrink;
}

Entity makeBox(Kind kind, Vec3 pos, Vec3 size)
{
    Entity e;
    e.kind = kind;
    e.pos = pos;
    e.size = size;
    e.solid = kind == Kind::Floor || kind == Kind::Wall || kind == Kind::Reindeer;
    return e;
}

// Point au sol de l'arene, en fraction de la salle
Vec3 roomAt(float u, float v)
{
    return { S.roomMin.x + u * (S.roomMax.x - S.roomMin.x), S.roomMin.y, S.roomMin.z + v * (S.roomMax.z - S.roomMin.z) };
}

const Round& currentRound() { return kRounds[std::clamp(kMaxHp - S.hp, 0, kMaxHp - 1)]; }

// Aucun solide dans la boite, et le lutin a plus de `margin` m
bool spotFree(const World& w, const Entity& b, float margin)
{
    for (const Entity& e : w.entities)
        if (e.solid && overlap(b, e)) return false;
    Entity p = w.player;
    p.size = { p.size.x + 2 * margin, p.size.y + 2 * margin, p.size.z + 2 * margin };
    return !overlap(b, p);
}

// Coque de la salle : sol, plafond, murs exterieurs, ecran geant et foyer. Le reste de la finale part.
bool isShell(const World& w, const Entity& e)
{
    if (e.kind != Kind::Floor && e.kind != Kind::Wall) return false;
    if (e.model == kFireplaceModel || e.model == kScreenModel) return true;
    if (isOuterShell(w, e)) return true;
    float bottom = e.pos.y - e.size.y / 2, top = e.pos.y + e.size.y / 2;
    return top <= w.boundsMin.y + 0.01f || bottom >= w.boundsMax.y - 0.01f;
}

// --- Effets (particules : Game ne les fait pas avancer en etat Boss, voir bossUpdate) ---
void sparksAt(Vector3 at, Color a, Color b, int count, float speed)
{
    Burst fx;
    fx.count = count; fx.color = a; fx.color2 = b;
    fx.speed = speed; fx.size = 0.11f; fx.life = 0.7f; fx.gravity = 4.f; fx.drag = 2.f;
    fx.glow = true; fx.jitter = 0.4f;
    particles().burst(at, fx);
}

void confettiAt(Vector3 at, int count)
{
    Burst c;
    c.count = count; c.rainbow = true; c.spread = 0.6f; c.speed = 8.f; c.size = 0.11f;
    c.life = 1.8f; c.gravity = 9.f; c.drag = 1.2f; c.jitter = 0.4f;
    particles().burst(at, c);
}

// --- Cadeaux et cheminees ---
bool hasGift(const World& w)
{
    for (const Entity& e : w.entities)
        if (e.kind == Kind::Gift) return true;
    return false;
}

// Toujours un cadeau a prendre : sur la pile de la finale, sinon a cote du depart
void ensureGift(World& w)
{
    if (w.carryingGift || hasGift(w)) return;
    spawnGiftAtPile(w);
    if (hasGift(w)) return;
    Entity g = makeBox(Kind::Gift, { S.start.x, S.startFeet + 0.25f, S.start.z + 1.5f }, { 0.5f, 0.5f, 0.5f });
    g.model = GetRandomValue(0, kGiftVariants - 1);
    w.entities.push_back(g);
}

// Corps solide (invisible) de la cheminee de la manche i, au sol ou sur sa baie
Entity portBody(int i)
{
    const PortSpot& s = kPorts[i % kMaxHp];
    bool onRack = s.rack >= 0 && s.rack < kRackCount && S.rackPlaced[s.rack];
    Vec3 c = onRack ? roomAt(kRacks[s.rack].u, kRacks[s.rack].v) : roomAt(s.u, s.v);
    float base = c.y + (onRack ? kRackHeight : 0.f);
    Entity body = makeBox(Kind::Wall, { c.x, base + kPortSize.y / 2, c.z }, kPortSize);
    body.visible = false;
    body.model = kTag;
    return body;
}

// Ouvre la cheminee de la manche (corps solide invisible + zone de livraison, comme dans level.cpp)
void openPort(World& w)
{
    const int round = kMaxHp - S.hp;
    Entity body = portBody(round);
    // Place prise (le lutin est dessus) : la cheminee d'une autre manche ; aucune : sans corps solide
    for (int k = 1; k < kMaxHp && !spotFree(w, body, 0.3f); ++k) body = portBody(round + k);
    if (!spotFree(w, body, 0.3f)) {
        body = portBody(round);
        body.solid = false;
    }
    Entity zone = body;
    zone.kind = Kind::Chimney;
    zone.solid = false;
    zone.visible = true;
    zone.model = round % kChimneyVariants;
    w.entities.push_back(body);
    w.entities.push_back(zone);
    S.portOpen = true;
    S.portPos = zone.pos;
    TraceLog(LOG_INFO, "BOSS cheminee ouverte en (%.1f, %.1f, %.1f)", zone.pos.x, zone.pos.y, zone.pos.z);
}

void closePorts(World& w)
{
    auto& E = w.entities;
    E.erase(std::remove_if(E.begin(), E.end(),
                           [](const Entity& e) { return e.kind == Kind::Chimney || (e.kind == Kind::Wall && e.model == kTag); }),
            E.end());
    S.portOpen = false;
}

// --- Presses ---
// Hauteur d'arret en (x, z) : dessus du plus haut solide bas sous l'emprise (sol, baie, cheminee, foyer)
float pressStop(const World& w, float x, float z)
{
    float stop = S.roomMin.y;
    for (const Entity& e : w.entities) {
        if (!e.solid) continue;
        float top = e.pos.y + e.size.y / 2;
        if (top > S.roomMin.y + kPressMaxStop) continue;
        if (std::fabs(e.pos.x - x) * 2 < e.size.x + kPressSize && std::fabs(e.pos.z - z) * 2 < e.size.z + kPressSize)
            stop = std::max(stop, top);
    }
    return stop;
}

void addPress(const World& w, float x, float z, float warn)
{
    if ((int)S.presses.size() >= kMaxPresses) return;
    const float m = kPressSize / 2 + 0.05f;
    x = std::clamp(x, S.roomMin.x + m, S.roomMax.x - m - 0.3f);   // pas dans l'ecran geant (mur x max)
    z = std::clamp(z, S.roomMin.z + m, S.roomMax.z - m);
    Press p;
    p.at = { x, pressStop(w, x, z), z };
    p.warn = warn;
    S.presses.push_back(p);
}

// Entite dessinee par drawLevel (presse : travel.y != 0, zone rayee a l'impact)
Entity pressEntity(const Press& p)
{
    const float h = S.roomMax.y - S.roomMin.y;   // colonne de la hauteur de la salle : le haut reste dans le plafond
    Entity e = makeBox(Kind::Hazard, {}, { kPressSize, h, kPressSize });
    e.origin = { p.at.x, p.at.y + h / 2, p.at.z };
    e.travel = { 0.f, kPressLift, 0.f };
    e.pos = { e.origin.x, e.origin.y + kPressLift * p.raise, e.origin.z };
    e.model = kTag;
    return e;
}

void slamFx(const Press& p)
{
    Burst dust;
    dust.count = 26; dust.color = { 210, 205, 220, 200 }; dust.color2 = { 150, 140, 160, 170 };
    dust.dir = { 0.f, 1.f, 0.f }; dust.spread = 1.f; dust.speed = 4.f; dust.size = 0.15f;
    dust.life = 0.5f; dust.gravity = 3.f; dust.drag = 3.f; dust.jitter = kPressSize / 2;
    particles().burst({ p.at.x, p.at.y + 0.1f, p.at.z }, dust);
    sparksAt({ p.at.x, p.at.y + 0.1f, p.at.z }, { 255, 200, 80, 255 }, { 255, 90, 30, 255 }, 18, 5.f);
    playFootstep(1.f);
}

void updatePresses(float dt)
{
    for (Press& p : S.presses) {
        p.armed = false;
        if (p.retract) {
            p.raise = std::min(1.f, p.raise + dt / kPressRise);
            p.dead = p.raise >= 1.f;
            continue;
        }
        p.t += dt;
        float u = p.t - p.warn;
        if (u < 0.f) {
            p.raise = 1.f;
        } else if (u < kPressFall) {
            float k = u / kPressFall;
            p.raise = 1.f - k * k;   // chute qui accelere
            p.armed = true;
        } else if (u < kPressFall + kPressDown) {
            p.raise = 0.f;
            p.armed = true;
            if (!p.slammed) { p.slammed = true; slamFx(p); }
        } else if (u < kPressFall + kPressDown + kPressRise) {
            p.raise = (u - kPressFall - kPressDown) / kPressRise;
        } else {
            p.dead = true;
        }
    }
    S.presses.erase(std::remove_if(S.presses.begin(), S.presses.end(), [](const Press& p) { return p.dead; }),
                    S.presses.end());
}

// --- Pare-feu ---
void addLaser()
{
    Laser l;
    l.alongX = S.laserAlongX;
    if (l.alongX) {   // part de l'ecran geant
        l.from = S.roomMax.x - kLaserEdge;
        l.to = S.roomMin.x + kLaserEdge;
    } else {
        l.from = S.laserFlip ? S.roomMin.z + kLaserEdge : S.roomMax.z - kLaserEdge;
        l.to = S.laserFlip ? S.roomMax.z - kLaserEdge : S.roomMin.z + kLaserEdge;
        S.laserFlip = !S.laserFlip;
    }
    l.speed = currentRound().laserSpeed;
    l.pos = l.from;
    S.laserAlongX = !S.laserAlongX;
    S.lasers.push_back(l);
    playGlitchSfx(GLITCH_SFX_3, 1.4f);
}

void updateLasers(float dt)
{
    for (Laser& l : S.lasers) {
        l.t += dt;
        float len = std::fabs(l.to - l.from), run = std::max(0.f, l.t - kLaserCharge) * l.speed;
        float k = std::min(1.f, l.t / kLaserCharge);
        l.height = kLaserHeight * std::max(0.05f, k * k * (3.f - 2.f * k));   // sort du sol
        l.pos = l.from + (l.to > l.from ? 1.f : -1.f) * std::min(run, len);
        l.armed = l.t >= kLaserCharge;
        l.dead = run >= len;
    }
    S.lasers.erase(std::remove_if(S.lasers.begin(), S.lasers.end(), [](const Laser& l) { return l.dead; }),
                   S.lasers.end());
}

// Entite dessinee par drawLevel (piege sans travel.y : laser)
Entity laserEntity(const Laser& l)
{
    const float sx = S.roomMax.x - S.roomMin.x, sz = S.roomMax.z - S.roomMin.z;
    const float cx = (S.roomMin.x + S.roomMax.x) / 2, cz = (S.roomMin.z + S.roomMax.z) / 2;
    const float y = S.roomMin.y + l.height / 2;
    Entity e = l.alongX ? makeBox(Kind::Hazard, { l.pos, y, cz }, { kLaserThick, l.height, sz })
                        : makeBox(Kind::Hazard, { cx, y, l.pos }, { sx, l.height, kLaserThick });
    e.model = kTag;
    return e;
}

// Les pieges du boss dans le World, a jour (retires puis remis a chaque image)
void syncHazards(World& w)
{
    auto& E = w.entities;
    E.erase(std::remove_if(E.begin(), E.end(), [](const Entity& e) { return e.kind == Kind::Hazard && e.model == kTag; }),
            E.end());
    for (const Press& p : S.presses) E.push_back(pressEntity(p));
    for (const Laser& l : S.lasers) E.push_back(laserEntity(l));
}

// Presse qui tombe ou pare-feu qui balaie sur le lutin : le piege en cause, sinon nullptr
const char* playerHit(const World& w)
{
    for (const Press& p : S.presses)
        if (p.armed && overlap(w.player, pressEntity(p), kHitShrink)) return "presse";
    for (const Laser& l : S.lasers)
        if (l.armed && overlap(w.player, laserEntity(l), kLaserShrink)) return "pare-feu";
    return nullptr;
}

// Plus aucun danger : presses qui remontent, pare-feu coupe
void cancelAttacks()
{
    for (Press& p : S.presses) p.retract = true;
    for (const Laser& l : S.lasers) {
        Entity e = laserEntity(l);
        sparksAt(toV(e.pos), { 255, 60, 60, 255 }, WHITE, 20, 3.f);
    }
    S.lasers.clear();
}

// --- Deroulement ---
void hitPlayer(World& w, const char* cause)
{
    Vector3 at = toV(w.player.pos);
    respawnPlayer(w);   // retour au depart, le cadeau porte retourne sur la pile
    S.invulnerable = kInvulnerable;
    S.hitText = 1.8f;
    S.flash = 1.f;
    S.flashColor = kHitRed;
    ++S.playerHits;
    Burst fx;
    fx.count = 50; fx.color = { 255, 50, 40, 255 }; fx.color2 = { 255, 180, 40, 255 };
    fx.speed = 7.f; fx.size = 0.14f; fx.life = 0.9f; fx.gravity = 12.f; fx.jitter = 0.3f;
    particles().burst(at, fx);
    sparksAt(toV(w.player.pos), { 120, 255, 200, 255 }, WHITE, 40, 3.f);   // le lutin se rematerialise
    playGlitchSfx(GLITCH_SFX_TELEPORT, 1.f);
    TraceLog(LOG_INFO, "BOSS lutin touche (%s) : retour au depart (%d)", cause, S.playerHits);
}

void startFight(World& w)
{
    closePorts(w);
    S.phase = Phase::Fight;
    S.phaseTime = 0.f;
    S.pressTimer = kFirstPress;
    S.laserTimer = std::min(kFirstLaser, currentRound().laserEvery);
    openPort(w);
    playGlitchSfx(GLITCH_SFX_4, 1.4f);
}

void startDying(World& w, bool gaveUp)
{
    S.phase = Phase::Dying;
    S.phaseTime = 0.f;
    S.gaveUp = gaveUp;
    S.deathFx = 0.f;
    cancelAttacks();
    if (gaveUp) closePorts(w);
    if (settings().screenFlashes) startScreenGlitch(1.2f);
    playGlitchSfx(GLITCH_SFX_2, 0.5f);
    TraceLog(LOG_INFO, "BOSS %s apres %.1f s", gaveUp ? "abandon (securite de temps)" : "vaincu", S.elapsed);
}

void onDelivery(World& w)
{
    // La cheminee livree reste pendant le repit : toutes livrees, l'ecran geant vacille (drawLevel)
    S.portOpen = false;
    S.hp = std::max(0, S.hp - 1);
    cancelAttacks();
    S.flash = 1.f;
    S.flashColor = kBossBlue;
    sparksAt(toV(S.screen), kBossBlue, WHITE, 70, 9.f);
    confettiAt(toV(S.portPos), 60);
    playGlitchSfx(GLITCH_SFX_2, 0.8f);
    TraceLog(LOG_INFO, "BOSS correctif installe : %d / %d PV (%.1f s)", S.hp, kMaxHp, S.elapsed);
    if (S.hp <= 0) {
        startDying(w, false);
    } else {
        S.phase = Phase::Hurt;
        S.phaseTime = 0.f;
    }
}

void finish(World& w)
{
    S.phase = Phase::Done;
    S.done = true;
    S.presses.clear();
    S.lasers.clear();
    syncHazards(w);   // plus de pieges dans le decor de l'ecran de victoire
    closePorts(w);
    TraceLog(LOG_INFO, "BOSS termine en %.1f s (%d retours au depart)", S.elapsed, S.playerHits);
}

void updateAttacks(const World& w, float dt)
{
    const Round& r = currentRound();
    S.pressTimer -= dt;
    if (S.pressTimer <= 0.f && S.invulnerable <= 0.f) {   // pas de presse sur un lutin qui reapparait
        S.pressTimer = r.pressEvery;
        const Vec3& p = w.player.pos;
        addPress(w, p.x, p.z, r.pressWarn);   // sur le lutin : rester immobile ne marche pas
        if (r.presses >= 2) {                 // la ou il va : courir tout droit non plus
            float lead = kPressLead * (r.pressWarn + kPressFall);
            float lx = p.x + w.player.vel.x * lead, lz = p.z + w.player.vel.z * lead;
            if (std::hypot(lx - p.x, lz - p.z) > kPressSize) addPress(w, lx, lz, r.pressWarn);
        }
        for (int i = 2; i < r.presses; ++i) {
            float a = (float)GetRandomValue(0, 359) * DEG2RAD;
            addPress(w, p.x + std::cos(a) * kPressSpread, p.z + std::sin(a) * kPressSpread, r.pressWarn);
        }
    }
    if (r.laserEvery > 0.f) {
        S.laserTimer -= dt;
        if (S.laserTimer <= 0.f && S.lasers.empty()) {
            S.laserTimer = r.laserEvery;
            addLaser();
        }
    }
}

// Colonne d'etincelles au-dessus de la cheminee ouverte : visible de toute la salle
void beaconFx(float dt)
{
    if (!S.portOpen || (S.beacon -= dt) > 0.f) return;
    S.beacon = 0.07f;
    Burst b;
    b.count = 2; b.color = kPatchGold; b.color2 = { 140, 220, 255, 255 };
    b.dir = { 0.f, 1.f, 0.f }; b.spread = 0.12f; b.speed = 4.f; b.size = 0.1f;
    b.life = 1.4f; b.gravity = -1.f; b.drag = 0.3f; b.glow = true; b.jitter = 0.35f;
    particles().burst({ S.portPos.x, S.portPos.y + kPortSize.y / 2, S.portPos.z }, b);
}

void deathFx(float dt)
{
    if ((S.deathFx -= dt) > 0.f) return;
    S.deathFx = 0.22f;
    Vector3 at = { S.screen.x, S.screen.y + (float)GetRandomValue(-25, 25) / 10.f,
                   S.screen.z + (float)GetRandomValue(-50, 50) / 10.f };
    sparksAt(at, kBossBlue, WHITE, 30, 7.f);
    confettiAt(at, 30);
    if (S.deathBursts++ % 3 == 0) playGlitchSfx(GLITCH_SFX_1 + GetRandomValue(0, 4), 0.6f + (float)GetRandomValue(0, 6) / 10.f);
}

// --- HUD ---
void textShadow(const char* t, int x, int y, int size, Color c)
{
    DrawText(t, x + 2, y + 2, size, { 0, 0, 0, (unsigned char)(c.a * 0.6f) });
    DrawText(t, x, y, size, c);
}

void textCentered(const char* t, int y, int size, Color c)
{
    const int w = GetScreenWidth();
    while (size > 12 && MeasureText(t, size) > w - 40) size -= 2;   // fenetre etroite
    textShadow(t, (w - MeasureText(t, size)) / 2, y, size, c);
}

// Alerte sur bandeau sombre borde de couleur : lisible sur les briques rouges de la salle
void textBanner(const char* t, int y, int size, Color c)
{
    const int w = GetScreenWidth();
    while (size > 12 && MeasureText(t, size) > w - 80) size -= 2;
    const float tw = (float)MeasureText(t, size);
    const Rectangle r = { (w - tw) / 2.f - 24.f, y - 10.f, tw + 48.f, size + 20.f };
    DrawRectangleRounded(r, 0.3f, 8, { 0, 0, 0, (unsigned char)(190.f * c.a / 255.f) });
    DrawRectangleRoundedLinesEx(r, 0.3f, 8, 2.f, ColorAlpha(c, 0.8f * c.a / 255.f));
    textCentered(t, y, size, c);
}

void drawLifeBar(int sw, float t, bool flashes)
{
    const int barW = std::max(200, std::min(560, sw - 460)), barH = 22;
    const int by = 66;
    // Le serveur encaisse : la barre tremble
    int shake = S.phase == Phase::Hurt && flashes ? (int)(std::sin(t * 60.f) * 5.f * (1.f - S.phaseTime / kHurtTime)) : 0;
    const int bx = (sw - barW) / 2 + shake;
    textCentered("NAUGHTY_LIST.SYS", 36, 26, RAYWHITE);
    DrawRectangle(bx - 3, by - 3, barW + 6, barH + 6, kPanel);
    float shown = std::clamp(S.shownHp / kMaxHp, 0.f, 1.f), real = (float)S.hp / kMaxHp;
    DrawRectangle(bx, by, (int)(barW * shown), barH, { 255, 225, 225, 255 });   // vie qui part (pale)
    DrawRectangle(bx, by, (int)(barW * std::min(shown, real)), barH, kBossRed);
    for (int i = 1; i < kMaxHp; ++i) DrawRectangle(bx + barW * i / kMaxHp - 1, by, 2, barH, kPanel);
    DrawRectangleLines(bx - 3, by - 3, barW + 6, barH + 6, kBossBlue);
    int percent = S.phase == Phase::Intro ? (int)(shown * 100.f + 0.5f) : S.hp * 100 / kMaxHp;
    const char* integ = TextFormat("INTEGRITE  %d %%", percent);
    DrawText(integ, bx + (barW - MeasureText(integ, 16)) / 2, by + 3, 16, RAYWHITE);
    const char* sub = S.phase == Phase::Intro ? "Redemarrage en mode sans echec..."
                    : S.phase == Phase::Dying ? "Suppression en cours..." : currentRound().name;
    textCentered(sub, by + barH + 8, 18, { 170, 190, 230, 255 });
}

void drawObjective(const World& w, int sw, int sh)
{
    const char* goal = w.carryingGift ? "Livre le cadeau dans la cheminee qui scintille  (E)"
                                      : "Prends un cadeau sur la pile, pres du depart  (E)";
    if (w.carryingGift && !S.portOpen) goal = "Garde ton cadeau : une cheminee va s'ouvrir";
    const char* help = currentRound().laserEvery > 0.f
                     ? "Presse : quitte la zone rayee     Pare-feu : saute par-dessus ou monte sur une baie"
                     : "Presse : quitte la zone rayee au sol avant qu'elle tombe";
    const int size = 24, helpSize = 18, y = sh - 84;
    int bw = std::min(sw - 20, std::max(MeasureText(goal, size), MeasureText(help, helpSize)) + 40);
    DrawRectangleRounded({ (sw - bw) / 2.f, y - 10.f, (float)bw, 66.f }, 0.3f, 8, { 0, 0, 0, 150 });
    textCentered(goal, y, size, w.carryingGift ? kPatchGold : RAYWHITE);
    textCentered(help, y + 32, helpSize, { 180, 190, 210, 255 });
}
}   // namespace

void bossStart(World& w)
{
    S = State{};
    S.phase = Phase::Intro;
    // Etat sain, quels que soient les bugs laisses : gravite normale, murs solides, textures, rien de fige
    w.gravity = World{}.gravity;
    w.noclip = false;
    w.texturesVisible = true;
    w.frozen = false;
    w.player.size = { 0.6f, 1.2f, 0.6f };
    w.carryingGift = false;
    S.roomMin = w.boundsMin;
    S.roomMax = w.boundsMax;

    // Arene degagee : on garde la coque de la salle de la finale, le reste part (cheminees, cadeaux, pieges)
    auto& E = w.entities;
    E.erase(std::remove_if(E.begin(), E.end(), [&](const Entity& e) { return !isShell(w, e); }), E.end());
    respawnPlayer(w);   // depart de la finale, sans elan
    S.start = w.player.pos;
    S.startFeet = w.player.pos.y - w.player.size.y / 2;
    S.screen = { S.roomMax.x - 1.f, (S.roomMin.y + S.roomMax.y) / 2, (S.roomMin.z + S.roomMax.z) / 2 };
    for (const Entity& e : E)
        if (e.model == kScreenModel) S.screen = { e.pos.x - e.size.x / 2 - 0.6f, e.pos.y, e.pos.z };

    // Baies serveur (indestructibles), loin du lutin et de tout solide
    for (int i = 0; i < kRackCount; ++i) {
        const Rack& r = kRacks[i];
        Vec3 c = roomAt(r.u, r.v);
        Entity rack = makeBox(Kind::Floor, { c.x, c.y + kRackHeight / 2, c.z }, { r.size, kRackHeight, r.size });
        rack.model = kTag;
        S.rackPlaced[i] = spotFree(w, rack, 1.5f);
        if (S.rackPlaced[i]) E.push_back(rack);
    }
    if (playerStuck(w)) unstickPlayer(w);
    ensureGift(w);
    playGlitchSfx(GLITCH_SFX_4, 0.7f);   // le serveur redemarre
    TraceLog(LOG_INFO, "BOSS naughty_list.sys : debut du combat (%d PV)", kMaxHp);
}

void bossUpdate(World& w, float dt)
{
    if (S.phase == Phase::Off || S.phase == Phase::Done) return;
    S.phaseTime += dt;
    S.elapsed += dt;
    S.flash = std::max(0.f, S.flash - 2.f * dt);
    S.hitText = std::max(0.f, S.hitText - dt);
    S.invulnerable = std::max(0.f, S.invulnerable - dt);
    float speed = S.phase == Phase::Intro ? kMaxHp / (kIntroTime * 0.6f) : 1.5f;   // PV par seconde
    if (S.shownHp < S.hp) S.shownHp = std::min((float)S.hp, S.shownHp + speed * dt);
    else S.shownHp = std::max((float)S.hp, S.shownHp - speed * dt);
    particles().update(dt, w.gravity >= 0.f ? 1.f : -1.f, w.frozen);

    if (IsKeyPressed(KEY_F5) && S.phase != Phase::Dying) {   // debug : combat passe
        S.hp = 0;
        closePorts(w);
        startDying(w, false);
    }
    switch (S.phase) {
    case Phase::Intro:
        ensureGift(w);
        if (S.phaseTime >= kIntroTime) startFight(w);
        break;
    case Phase::Fight:
        ensureGift(w);
        if (!w.frozen) updateAttacks(w, dt);
        // Livraison (updatePlayer, touche E) : la cheminee ouverte vient d'etre marquee livree
        for (const Entity& e : w.entities)
            if (e.kind == Kind::Chimney && e.used) { onDelivery(w); break; }
        beaconFx(dt);
        break;
    case Phase::Hurt:
        ensureGift(w);
        if (S.phaseTime >= kHurtTime) startFight(w);
        break;
    case Phase::Dying:
        deathFx(dt);
        if (S.phaseTime >= kDeathTime) {
            finish(w);
            return;
        }
        break;
    default:
        break;
    }
    if (!w.frozen) {
        updatePresses(dt);
        updateLasers(dt);
    }
    syncHazards(w);
    // Game ne teste pas les pieges en etat Boss : presses, pare-feu et chute hors du niveau ici
    if (S.phase != Phase::Dying) {
        const char* cause = isOutOfLevel(w) ? "chute" : S.invulnerable <= 0.f ? playerHit(w) : nullptr;
        if (cause) hitPlayer(w, cause);
        if (S.elapsed >= kSafetyTime) startDying(w, true);
    }
    // HUD provisoire (drawHUD) : chrono du combat et stabilite du serveur
    w.timeLeft = S.elapsed;
    w.stability = (float)S.hp / kMaxHp;
}

void bossDraw(const World& w)
{
    if (S.phase == Phase::Off) return;
    const int sw = GetScreenWidth(), sh = GetScreenHeight();
    const float t = (float)GetTime();
    const bool flashes = settings().screenFlashes;   // photosensibilite : pas de flash ni de clignotement

    // Flash : rouge quand le lutin est touche, bleu quand le serveur l'est (bordure seule sans flashs)
    if (S.flash > 0.f) {
        if (flashes) DrawRectangle(0, 0, sw, sh, ColorAlpha(S.flashColor, 0.3f * S.flash));
        else DrawRectangleLinesEx({ 0.f, 0.f, (float)sw, (float)sh }, 8.f, ColorAlpha(S.flashColor, 0.8f * S.flash));
    }
    drawLifeBar(sw, t, flashes);

    if (S.phase == Phase::Intro) {
        float a = std::clamp(std::min(S.phaseTime / 0.4f, (kIntroTime - S.phaseTime) / 0.5f), 0.f, 1.f);
        int y = (int)(sh * 0.26f);
        textCentered("LE SERVEUR SE REVEILLE", y, 52, ColorAlpha(kBossBlue, a));
        textCentered("naughty_list.sys a pris le controle du serveur central.", y + 66, 22, ColorAlpha(RAYWHITE, a));
        textCentered("Livre des cadeaux dans les cheminees qu'il ouvre : chaque livraison le corrompt.", y + 96, 22,
                     ColorAlpha(kPatchGold, a));
    }
    bool charging = false;
    for (const Laser& l : S.lasers) charging = charging || !l.armed;
    const int alertY = std::max((int)(sh * 0.2f), 140);   // sous la barre de vie, meme en petite fenetre
    if (charging && S.phase == Phase::Fight) {
        float a = flashes ? 0.8f + 0.2f * std::sin(t * 12.f) : 1.f;
        textBanner("PARE-FEU EN APPROCHE : SAUTE PAR-DESSUS !", alertY, 34, ColorAlpha(kWarnRed, a));
    }
    if (S.hitText > 0.f && S.phase != Phase::Dying)
        textBanner("SEGMENTATION FAULT : retour au depart", alertY + 72, 32,
                   ColorAlpha(kWarnRed, std::min(1.f, S.hitText / 0.4f)));
    if (S.phase == Phase::Hurt) {
        float a = std::clamp((kHurtTime - S.phaseTime) / 0.4f, 0.f, 1.f);
        int y = (int)(sh * 0.28f);
        textCentered("CORRECTIF INSTALLE", y, 46, ColorAlpha(kPatchGold, a));
        textCentered(TextFormat("naughty_list.sys : -%d %%     une autre cheminee s'ouvre...", 100 / kMaxHp), y + 56, 22,
                     ColorAlpha(RAYWHITE, a));
    }
    if (S.phase == Phase::Dying || S.phase == Phase::Done) {
        float k = std::min(1.f, S.phaseTime / kDeathTime);
        int y = (int)(sh * 0.28f);
        textCentered(S.gaveUp ? "LE SERVEUR ABANDONNE" : "NAUGHTY_LIST.SYS SUPPRIME", y, 50, kPatchGold);
        textCentered(S.gaveUp ? "Le lutin a tenu bon : redemarrage force..." : "Redemarrage propre du serveur...", y + 62, 24,
                     RAYWHITE);
        int pw = std::min(420, sw - 80), px = (sw - pw) / 2, py = y + 104;
        DrawRectangle(px - 3, py - 3, pw + 6, 20, kPanel);
        DrawRectangle(px, py, (int)(pw * k), 14, kBossBlue);
        DrawRectangleLines(px - 3, py - 3, pw + 6, 20, RAYWHITE);
    } else {
        drawObjective(w, sw, sh);
    }
}

bool bossDone() { return S.done; }
