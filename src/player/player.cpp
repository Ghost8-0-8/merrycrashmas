#include "player/player.hpp"
#include "ui/ui.hpp"
#include "level/level.hpp"
#include "utils/spritesheet.hpp"
#include "raylib.h"
#include "rlgl.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
// --- Reglages du lutin ---
constexpr float kSpeed = 6.f;          // m/s
constexpr float kGroundAccel = 60.f;   // m/s^2 : vitesse max atteinte en 0,1 s
constexpr float kGroundDecel = 80.f;   // m/s^2 : arret en 0,075 s (leger glissement)
constexpr float kAirAccel = 40.f;      // m/s^2 : controle en l'air un peu reduit
constexpr float kAirDecel = 40.f;
constexpr float kJumpHeight = 1.4f;    // m, saut maximal (Espace maintenu) a taille normale, quelle que soit la gravite
constexpr float kBaseHeight = 1.2f;    // taille normale du lutin (SCALE_NOT_FOUND la change)
constexpr float kJumpReleaseGravity = 2.f;   // gravite x2 en montee si on relache Espace : saut court (~1 m)
constexpr float kMinJumpTime = 0.1f;   // s de montee garantie : un simple tap passe une marche de 1 m
constexpr float kCoyoteTime = 0.1f;    // s : on peut encore sauter juste apres avoir quitte un bord
constexpr float kJumpBuffer = 0.12f;   // s : Espace appuye juste avant d'atterrir compte quand meme
constexpr float kMaxFall = 30.f;       // m/s
constexpr float kPickupRange = 1.5f;   // m
constexpr float kEps = 0.001f;
constexpr float kStep = 0.3f;          // petite marche franchie sans sauter (bord d'une plateforme mobile)
constexpr float kMaxStep = 1.f / 120.f;   // s, pas de simulation max du lutin (anti-traversee)
constexpr float kMaxUnstick = 1.2f;    // m, sortie directe par une face ; au-dela, recherche autour (3 m max)

// --- Ombre (repere d'atterrissage) ---
constexpr float kShadowRadius = 0.45f;     // m, au contact du sol
constexpr float kShadowMaxDist = 12.f;     // m, au-dela plus d'ombre
constexpr float kShadowTolerance = 0.05f;  // m, surface a peine au-dessus des pieds acceptee
constexpr float kTurnSpeed = 20.f;     // rotation du lutin (1/s)
constexpr float kCorner = 0.22f;       // m : la tete qui accroche un bord de moins que ca glisse a cote
constexpr float kGiftSpring = 140.f;   // cadeau porte : raideur et amortissement du balancement
constexpr float kGiftDamping = 9.f;
constexpr float kGiftLag = 0.035f;     // s de retard du cadeau sur le lutin
constexpr float kAppearTime = 0.45f;   // s pour se materialiser
constexpr float kResizeSpeed = 14.f;   // 1/s, la taille affichee suit la vraie taille
constexpr float kDirMargin = 0.25f;    // marge avant de changer de planche de direction
constexpr float kLean = 0.14f;         // penche max du sprite en course laterale (environ 8 deg)
constexpr float kLandPose = 0.5f;      // m : pose de reception (jambes tendues) seulement aussi pres du sol
constexpr float kNearCamera = 0.9f;    // m : camera plus pres du lutin -> sprite pas dessine (taille normale)
constexpr float kFallStretch = 0.12f;  // etirement max du sprite en chute rapide

// --- Sprites : 4 planches de 8 x 4 (lignes : repos, saut, course, marche) ---
constexpr int kSheetCols = 8, kSheetRows = 4;
constexpr int kRowIdle = 0, kRowJump = 1, kRowRun = 2;
const SpriteAnim kIdleAnim = { kRowIdle, 8, 6.f, true };
const SpriteAnim kRunAnim = { kRowRun, 8, 14.f, true };

enum Dir { DIR_FACE, DIR_BACK, DIR_LEFT, DIR_RIGHT, DIR_COUNT };
const char* const kSheetPaths[DIR_COUNT] = {
    "assets/lutin/lutin-face.png", "assets/lutin/lutin-back.png",
    "assets/lutin/lutin-left.png", "assets/lutin/lutin-right.png",
};
SpriteSheet sheets[DIR_COUNT];

bool grounded = false;
float airTime = 0.f;       // temps depuis le dernier contact au sol (coyote time)
float jumpBuffer = 0.f;    // temps restant pendant lequel un appui sur Espace est memorise
bool jumping = false;      // en montee apres un saut (pour le saut court)
float jumpTime = 0.f;      // temps depuis le debut du saut
float lastUp = 1.f;        // sens de la gravite a la frame precedente
bool moving = false;
int carriedGift = 0;       // modele (Entity::model) du cadeau porte
float facing = 0.f;        // direction du lutin (radians, 0 = +z)
float animTime = 0.f;      // temps passe dans l'animation courante
int lastFootfall = -1;     // dernier appui de pied (son et poussiere des pas)
float squash = 0.f, squashVel = 0.f;   // > 0 etire, < 0 ecrase (ressort)
float shownHeight = 0.f;   // taille affichee : suit la vraie taille en douceur (SCALE_NOT_FOUND)
Vector3 giftSway{}, giftSwayVel{};   // decalage du cadeau porte (inertie)
float appear = 1.f;        // 0 -> 1 : le lutin se materialise (debut de niveau, reapparition)
int shownDirIndex = 0;     // planche affichee (voir drawPlayer)
float bonkSpeed = 0.f;     // vitesse de la tete contre un plafond pendant la frame (effet seulement)
float skidCooldown = 0.f;  // s avant la prochaine poussiere de derapage
// Solides sur lesquels le lutin vient de se poser pendant le sous-pas (ressorts, voir springBounce)
constexpr int kMaxContacts = 4;
const Entity* contacts[kMaxContacts] = {};
int contactCount = 0;

bool overlaps(const Entity& a, const Entity& b)
{
    return std::fabs(a.pos.x - b.pos.x) * 2 < a.size.x + b.size.x
        && std::fabs(a.pos.y - b.pos.y) * 2 < a.size.y + b.size.y
        && std::fabs(a.pos.z - b.pos.z) * 2 < a.size.z + b.size.z;
}

bool blocks(const World& w, const Entity& e)
{
    if (!e.solid) return false;
    if (e.kind == Kind::Wall) return !w.noclip;
    return true;   // sol, plafond, rennes : toujours solides
}

float& axisOf(Vec3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }
float axisOf(const Vec3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

// Le lutin, place en p, est-il dans un solide ?
bool stuckAt(const World& w, const Entity& p)
{
    for (const Entity& e : w.entities)
        if (blocks(w, e) && overlaps(p, e)) return true;
    return false;
}

// Si le lutin bute contre une marche basse (moins de kStep, a sa taille), il monte dessus.
bool stepUp(World& w)
{
    Entity& p = w.player;
    float up = w.gravity >= 0 ? 1.f : -1.f;
    float feet = p.pos.y - up * p.size.y / 2;
    float rise = 0.f;
    for (const Entity& e : w.entities) {
        if (!blocks(w, e) || !overlaps(p, e)) continue;
        float top = e.pos.y + up * e.size.y / 2;   // face de l'obstacle cote "haut"
        float r = (top - feet) * up;
        if (r <= 0.f || r > kStep * p.size.y / kBaseHeight) return false;
        rise = std::fmax(rise, r);
    }
    if (rise <= 0.f) return false;   // rien a franchir : deplacement normal
    p.pos.y += up * (rise + kEps);
    for (const Entity& e : w.entities)
        if (blocks(w, e) && overlaps(p, e)) { p.pos.y -= up * (rise + kEps); return false; }
    return true;
}

bool free(const World& w)
{
    for (const Entity& e : w.entities)
        if (blocks(w, e) && overlaps(w.player, e)) return false;
    return true;
}

// Saut : la tete accroche a peine le bord d'un obstacle -> on glisse a cote au lieu de se cogner
bool cornerNudge(World& w, const Entity& e)
{
    Entity& p = w.player;
    float limit = kCorner * p.size.y / kBaseHeight;
    float ox = (p.size.x + e.size.x) / 2 - std::fabs(p.pos.x - e.pos.x);
    float oz = (p.size.z + e.size.z) / 2 - std::fabs(p.pos.z - e.pos.z);
    Vec3 start = p.pos;
    if (ox <= limit && ox <= oz) p.pos.x += (p.pos.x < e.pos.x ? -1.f : 1.f) * (ox + kEps);
    else if (oz <= limit) p.pos.z += (p.pos.z < e.pos.z ? -1.f : 1.f) * (oz + kEps);
    else return false;
    if (free(w)) return true;
    p.pos = start;
    return false;
}

// Deplace sur un axe puis repousse hors des solides. axis : 0 = x, 1 = y, 2 = z
// canStep : monte sur une marche basse (au sol), ou se hisse sur un rebord rate de peu (en l'air)
void moveAxis(World& w, int axis, float delta, bool canStep = false)
{
    Entity& p = w.player;
    const Entity prev = p;   // position avant ce pas
    float* pp = axis == 0 ? &p.pos.x : axis == 1 ? &p.pos.y : &p.pos.z;
    *pp += delta;
    if (canStep && stepUp(w)) return;
    if (axis == 1 && delta * (w.gravity >= 0 ? 1.f : -1.f) > 0.f) {
        for (const Entity& e : w.entities)
            if (blocks(w, e) && overlaps(p, e) && cornerNudge(w, e)) return;
    }
    for (const Entity& e : w.entities) {
        if (!blocks(w, e) || !overlaps(p, e)) continue;
        // Deja dedans avant ce pas (pousse ou teleporte) : on le laisse en sortir en marchant
        // au lieu de le teleporter de l'autre cote d'un mur de 28 m
        if (overlaps(prev, e)) continue;
        float ep = axis == 0 ? e.pos.x : axis == 1 ? e.pos.y : e.pos.z;
        float half = ((axis == 0 ? e.size.x + p.size.x : axis == 1 ? e.size.y + p.size.y : e.size.z + p.size.z)) / 2;
        bool before = *pp < ep;
        *pp = before ? ep - half - kEps : ep + half + kEps;
        if (axis == 0) p.vel.x = 0;   // pas d'elan garde contre un mur
        if (axis == 2) p.vel.z = 0;
        if (axis == 1) {
            // Au sol si l'obstacle est du cote de la gravite
            bool obstacleBelow = !before;
            if ((w.gravity >= 0) == obstacleBelow) {
                grounded = true;
                if (contactCount < kMaxContacts) contacts[contactCount++] = &e;
            }
            else bonkSpeed = std::fmax(bonkSpeed, p.vel.y * (w.gravity >= 0 ? 1.f : -1.f));   // tete cognee
            p.vel.y = 0;
        }
    }
}

// Index du cadeau a portee, ou -1
int giftInReach(const World& w)
{
    const Entity& p = w.player;
    for (size_t i = 0; i < w.entities.size(); ++i) {
        const Entity& e = w.entities[i];
        if (e.kind != Kind::Gift || !e.visible) continue;
        float dx = e.pos.x - p.pos.x, dy = e.pos.y - p.pos.y, dz = e.pos.z - p.pos.z;
        if (dx * dx + dy * dy + dz * dz <= kPickupRange * kPickupRange) return (int)i;
    }
    return -1;
}

// Index de la cheminee pas encore livree a portee, ou -1
int chimneyInReach(const World& w)
{
    Entity reach = w.player;   // zone d'interaction un peu plus large que le lutin
    reach.size = { reach.size.x + 1.f, reach.size.y + 1.f, reach.size.z + 1.f };
    for (size_t i = 0; i < w.entities.size(); ++i) {
        const Entity& e = w.entities[i];
        if (e.kind == Kind::Chimney && !e.used && overlaps(reach, e)) return (int)i;
    }
    return -1;
}

void interact(World& w, PlayerEvents& ev)
{
    if (!w.carryingGift) {
        int i = giftInReach(w);
        if (i < 0) return;
        ev.picked = true;
        ev.giftPos = w.entities[i].pos;
        carriedGift = w.entities[i].model;
        w.entities.erase(w.entities.begin() + i);
        w.carryingGift = true;
        playSfx(SFX_PICKUP);
        return;
    }
    int c = chimneyInReach(w);
    if (c >= 0) {
        w.entities[c].used = true;   // une seule livraison par cheminee
        ev.delivered = true;
        ev.chimneyPos = w.entities[c].pos;
        w.carryingGift = false;
        playSfx(SFX_DELIVER);
        spawnGiftAtPile(w);
    }
}

// Rapproche la vitesse horizontale de (tx, tz) d'au plus maxDelta
void approach(Vec3& v, float tx, float tz, float maxDelta)
{
    float dx = tx - v.x, dz = tz - v.z;
    float d = std::sqrt(dx * dx + dz * dz);
    if (d <= maxDelta) { v.x = tx; v.z = tz; return; }
    v.x += dx / d * maxDelta;
    v.z += dz / d * maxDelta;
}

// L'ombre tombe-t-elle sur cette entite ? = le lutin y atterrirait-il ?
// Les plateformes cachees ne recoivent pas d'ombre tant que les textures sont la : ca devoilerait le chemin.
bool receivesShadow(const World& w, const Entity& e)
{
    if (e.kind == Kind::Chimney) return !w.noclip;   // son corps solide est un mur invisible
    if (!blocks(w, e)) return false;
    return e.visible || !w.texturesVisible;
}

// Surface ou le lutin se poserait en tombant (pieds a la hauteur feet)
struct Landing {
    float surface = 0.f;                     // hauteur de la face d'arrivee
    float x0 = 0.f, x1 = 0.f, z0 = 0.f, z1 = 0.f;   // etendue de cette face sous le lutin (pour l'ombre)
};

// Face (cote gravite) la plus haute parmi celles qui recouvrent l'empreinte du lutin, comme la collision.
// Faux au-dessus du vide.
bool landingBelow(const World& w, float feet, Landing& out)
{
    const Entity& p = w.player;
    float up = w.gravity >= 0 ? 1.f : -1.f;
    // Empreinte des pieds (90 %) et pas seulement le centre : au bord d'une plateforme l'ombre reste
    auto under = [&](const Entity& e) {
        return std::fabs(p.pos.x - e.pos.x) * 2 < e.size.x + p.size.x * 0.9f
            && std::fabs(p.pos.z - e.pos.z) * 2 < e.size.z + p.size.z * 0.9f;
    };
    bool found = false;
    for (const Entity& e : w.entities) {
        if (!receivesShadow(w, e) || !under(e)) continue;
        float s = e.pos.y + up * e.size.y / 2;               // face tournee vers le lutin
        if ((feet - s) * up < -kShadowTolerance) continue;   // surface pas sous les pieds
        if (!found || (s - out.surface) * up > 0) { out.surface = s; found = true; }
    }
    if (!found) return false;
    auto atSurface = [&](const Entity& e) {
        return receivesShadow(w, e) && std::fabs(e.pos.y + up * e.size.y / 2 - out.surface) <= 0.01f;
    };
    // Etendue : toutes les faces a cette hauteur sous l'empreinte (deux caisses jointives = une seule surface)
    bool first = true;
    for (const Entity& e : w.entities) {
        if (!atSurface(e) || !under(e)) continue;
        float x0 = e.pos.x - e.size.x / 2, x1 = e.pos.x + e.size.x / 2;
        float z0 = e.pos.z - e.size.z / 2, z1 = e.pos.z + e.size.z / 2;
        out.x0 = first ? x0 : std::fmin(out.x0, x0); out.x1 = first ? x1 : std::fmax(out.x1, x1);
        out.z0 = first ? z0 : std::fmin(out.z0, z0); out.z1 = first ? z1 : std::fmax(out.z1, z1);
        first = false;
    }
    // Plus les dalles accolees dans le prolongement, a portee du disque (meme rangee en z pour l'etendue en x,
    // meme colonne en x pour l'etendue en z) : un sol fait de plusieurs dalles n'a pas de coupure nette au
    // raccord, et un trou voisin garde la sienne
    const Landing core = out;
    const float reach = kShadowRadius * p.size.y / kBaseHeight;
    constexpr float kJoin = 0.02f;   // m : jeu entre deux dalles accolees
    for (const Entity& e : w.entities) {
        if (!atSurface(e) || under(e)) continue;
        float x0 = e.pos.x - e.size.x / 2, x1 = e.pos.x + e.size.x / 2;
        float z0 = e.pos.z - e.size.z / 2, z1 = e.pos.z + e.size.z / 2;
        if (z0 <= p.pos.z && p.pos.z <= z1 && x0 <= core.x1 + kJoin && x1 >= core.x0 - kJoin
            && x0 < p.pos.x + reach && x1 > p.pos.x - reach) {
            out.x0 = std::fmin(out.x0, x0); out.x1 = std::fmax(out.x1, x1);
        }
        if (x0 <= p.pos.x && p.pos.x <= x1 && z0 <= core.z1 + kJoin && z1 >= core.z0 - kJoin
            && z0 < p.pos.z + reach && z1 > p.pos.z - reach) {
            out.z0 = std::fmin(out.z0, z0); out.z1 = std::fmax(out.z1, z1);
        }
    }
    return true;
}

// Disque d'ombre a plat, plein au centre et fondu au bord (un bord net se lit comme un trou).
// Au bord d'une plateforme, centre ramene sur la face et disque coupe au bord : demi-disque sous les pieds,
// rien ne pend au-dessus du vide.
void shadowDisc(Vector3 c, float r, unsigned char alpha, const Landing& l)
{
    constexpr int kSeg = 24;
    const Color in = { 0, 0, 0, alpha }, out = { 0, 0, 0, 0 };
    c = { std::clamp(c.x, l.x0, l.x1), c.y, std::clamp(c.z, l.z0, l.z1) };
    auto at = [&](int i, float k) {
        float a = 2.f * PI * (float)i / kSeg;
        return Vector3{ std::clamp(c.x + std::cos(a) * r * k, l.x0, l.x1), c.y,
                        std::clamp(c.z + std::sin(a) * r * k, l.z0, l.z1) };
    };
    // Les deux sens de rotation : la face cachee est eliminee (vue d'en haut ou du plafond)
    auto tri = [](Vector3 a, Color ca, Vector3 b, Color cb, Vector3 d, Color cd) {
        rlColor4ub(ca.r, ca.g, ca.b, ca.a); rlVertex3f(a.x, a.y, a.z);
        rlColor4ub(cb.r, cb.g, cb.b, cb.a); rlVertex3f(b.x, b.y, b.z);
        rlColor4ub(cd.r, cd.g, cd.b, cd.a); rlVertex3f(d.x, d.y, d.z);
        rlColor4ub(ca.r, ca.g, ca.b, ca.a); rlVertex3f(a.x, a.y, a.z);
        rlColor4ub(cd.r, cd.g, cd.b, cd.a); rlVertex3f(d.x, d.y, d.z);
        rlColor4ub(cb.r, cb.g, cb.b, cb.a); rlVertex3f(b.x, b.y, b.z);
    };
    rlCheckRenderBatchLimit(kSeg * 18);
    rlBegin(RL_TRIANGLES);
    for (int i = 0; i < kSeg; ++i) {
        tri(c, in, at(i, 0.5f), in, at(i + 1, 0.5f), in);                  // centre plein
        tri(at(i, 0.5f), in, at(i, 1.f), out, at(i + 1, 1.f), out);        // couronne en degrade
        tri(at(i, 0.5f), in, at(i + 1, 1.f), out, at(i + 1, 0.5f), in);
    }
    rlEnd();
}

// ARRAY_OUT_OF_BOUNDS actif ? Glitch de la Tache 2 reconnu a son nom : a garder en phase avec wraparound.cpp
bool worldWraps(const World& w)
{
    for (const char* n : w.activeGlitches)
        if (n && std::strcmp(n, "ARRAY_OUT_OF_BOUNDS") == 0) return true;
    return false;
}

// Monde qui boucle, lutin au-dessus du vide : il va reapparaitre en haut de la piece (gravite inversee :
// en bas) a la meme position x/z, sans vitesse verticale (voir wraparound.cpp). Anneau orange sur la
// surface ou il retombera ensuite (viser le pilier du niveau 6, les chambres de l'histoire).
void drawWrapShadow(const World& w)
{
    const Entity& p = w.player;
    if (!worldWraps(w) || w.boundsMax.y <= w.boundsMin.y) return;
    float up = w.gravity >= 0 ? 1.f : -1.f;
    float spawn = up > 0 ? w.boundsMax.y - 1.f : w.boundsMin.y + 1.f;   // centre du lutin a la reapparition
    Landing land;
    if (!landingBelow(w, spawn - up * p.size.y / 2, land)) return;
    float y = land.surface + up * 0.02f;
    if (w.texturesVisible) shadowDisc({ p.pos.x, y, p.pos.z }, kShadowRadius * p.size.y / kBaseHeight, 60, land);
    const Color ring = { 255, 160, 0, 200 };
    for (float k : { 1.f, 0.92f, 0.84f })
        DrawCircle3D({ p.pos.x, y + up * 0.005f, p.pos.z }, p.size.x / 2 * k, { 1.f, 0.f, 0.f }, 90.f, ring);
}

// Ombre sous le lutin, projetee dans le sens de la gravite sur la surface ou il retomberait
void drawShadow(const World& w)
{
    const Entity& p = w.player;
    float up = w.gravity >= 0 ? 1.f : -1.f;
    float scale = p.size.y / kBaseHeight;
    float feet = p.pos.y - up * p.size.y / 2;
    Landing land;
    if (!landingBelow(w, feet, land)) { drawWrapShadow(w); return; }   // au-dessus du vide
    float dist = std::fmax(0.f, (feet - land.surface) * up);
    float t = dist / kShadowMaxDist;
    if (t >= 1.f) return;
    float r = kShadowRadius * scale * (1.f - 0.6f * t);
    // Jamais transparente : sur la moquette et le bois sombre elle doit rester lisible de haut
    unsigned char alpha = (unsigned char)(90.f + 70.f * (1.f - t));
    float y = land.surface + up * 0.02f;   // decalee pour ne pas clignoter avec la surface
    if (w.texturesVisible) shadowDisc({ p.pos.x, y, p.pos.z }, r, alpha, land);
    else DrawCircle3D({ p.pos.x, y, p.pos.z }, r, { 1.f, 0.f, 0.f }, 90.f, { 255, 255, 255, alpha });   // monde en fil de fer
    if (grounded || dist <= 0.6f * scale) return;
    // En l'air : empreinte exacte des pieds sur la surface d'arrivee (viser un rebord etroit)
    const Color mark = { 255, 235, 180, 150 };
    Vector3 at = { p.pos.x, y + up * 0.005f, p.pos.z };
    DrawCircle3D(at, p.size.x / 2, { 1.f, 0.f, 0.f }, 90.f, mark);
    DrawCircle3D(at, p.size.x / 2 * 0.9f, { 1.f, 0.f, 0.f }, 90.f, mark);
    if (dist <= 1.5f * scale) return;
    // Haut : pointilles des pieds a l'ombre (profondeur lisible quand la camera est derriere)
    for (float d = 0.1f; d + 0.15f < dist; d += 0.35f)
        DrawLine3D({ p.pos.x, feet - up * d, p.pos.z }, { p.pos.x, feet - up * (d + 0.15f), p.pos.z },
                   { 255, 235, 180, 70 });
}
}

bool playerStuck(const World& w) { return stuckAt(w, w.player); }

bool unstickPlayer(World& w)
{
    if (!playerStuck(w)) return true;
    Entity& p = w.player;
    float up = w.gravity >= 0 ? 1.f : -1.f;
    bool found = false;
    float best = 0.f;
    Vec3 bestPos{};
    // Candidats : sortir de chaque solide touche par l'une de ses 6 faces, sur un seul axe
    for (const Entity& e : w.entities) {
        if (!blocks(w, e) || !overlaps(p, e)) continue;
        for (int axis = 0; axis < 3; ++axis) {
            float half = (axisOf(e.size, axis) + axisOf(p.size, axis)) / 2 + kEps;
            for (float side : { -1.f, 1.f }) {
                Entity c = p;
                axisOf(c.pos, axis) = axisOf(e.pos, axis) + side * half;
                float dist = std::fabs(axisOf(c.pos, axis) - axisOf(p.pos, axis));
                if (dist > kMaxUnstick) continue;
                if (axis == 1 && side == up) dist *= 0.5f;   // on prefere remonter sur l'obstacle
                if ((found && dist >= best) || stuckAt(w, c)) continue;
                found = true;
                best = dist;
                bestPos = c.pos;
            }
        }
    }
    if (found) {
        p.pos = bestPos;
        p.vel.y = 0;
        return true;
    }
    // Repli (plusieurs solides, lutin qui regrandit...) : position libre la plus proche,
    // d'abord vers le "haut" de la gravite, puis autour, jusqu'a 3 m
    Vec3 start = p.pos;
    for (float r = 0.1f; r <= 3.f; r += 0.1f) {
        const float dirs[][3] = { { 0, up, 0 }, { 1, 0, 0 }, { -1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 },
                                  { 0.7f, 0, 0.7f }, { -0.7f, 0, 0.7f }, { 0.7f, 0, -0.7f }, { -0.7f, 0, -0.7f },
                                  { 0, -up, 0 } };
        for (auto& d : dirs) {
            p.pos = { start.x + d[0] * r, start.y + d[1] * r, start.z + d[2] * r };
            if (!playerStuck(w)) return true;
        }
    }
    p.pos = start;   // rien trouve : on laisse la physique faire
    return false;
}

void resetPlayerMotion()
{
    grounded = false;
    airTime = kCoyoteTime;   // pas de saut "coyote" en plein air apres une teleportation
    jumping = false;
    jumpBuffer = 0.f;
    lastFootfall = -1;
    squash = squashVel = 0.f;
    appear = 0.f;
    giftSway = giftSwayVel = {};
}

bool canPickup(const World& w) { return !w.carryingGift && giftInReach(w) >= 0; }
bool canDeliver(const World& w) { return w.carryingGift && chimneyInReach(w) >= 0; }
float playerFacing() { return facing; }
void setPlayerFacing(float yaw) { facing = yaw; }
bool playerGrounded() { return grounded; }


PlayerInput readPlayerInput(float camYaw, bool mirrored)
{
    // ZQSD sur AZERTY = WASD (touches physiques), ou fleches
    PlayerInput in;
    if (IsKeyDown(KEY_W) || IsKeyDown(KEY_UP)) in.fwd += 1;
    if (IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN)) in.fwd -= 1;
    if (IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) in.side += 1;
    if (IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT)) in.side -= 1;
    if (mirrored) in.side = -in.side;
    in.jumpPressed = IsKeyPressed(KEY_SPACE);
    in.jumpDown = IsKeyDown(KEY_SPACE);
    in.interact = IsKeyPressed(KEY_E);
    in.camYaw = camYaw;
    in.mirrored = mirrored;
    return in;
}

PlayerEvents updatePlayer(World& w, float dt, const PlayerInput& in)
{
    PlayerEvents ev;
    Entity& p = w.player;
    const float fwd = in.fwd, side = in.side, camYaw = in.camYaw;

    Vec3 forward = { std::sin(camYaw), 0, std::cos(camYaw) };
    Vec3 right = { -std::cos(camYaw), 0, std::sin(camYaw) };
    float mx = forward.x * fwd + right.x * side;
    float mz = forward.z * fwd + right.z * side;
    float len = std::sqrt(mx * mx + mz * mz);
    if (len > 0) {
        mx /= len; mz /= len;
        // Le lutin se tourne vite mais pas instantanement (par le plus court chemin)
        float d = std::remainder(std::atan2(mx, mz) - facing, 2.f * PI);
        facing += d * (1.f - std::exp(-kTurnSpeed * dt));
    }
    // Vitesse et saut proportionnels a la taille du lutin (miniature : petits pas, petits sauts)
    float scale = p.size.y / kBaseHeight;
    bool wasMoving = moving;
    moving = len > 0;
    if (moving != wasMoving) animTime = 0.f;
    // Course : l'animation suit la vitesse reelle (pas de patinage au demarrage)
    float speed = kSpeed * std::sqrt(scale);
    float speedRatio = std::sqrt(p.vel.x * p.vel.x + p.vel.z * p.vel.z) / speed;
    animTime += moving && grounded ? dt * std::clamp(speedRatio, 0.35f, 1.f) : dt;
    // Derapage (effet seulement) : demi-tour en pleine course, la vitesse va encore a l'oppose de la commande
    skidCooldown = std::fmax(0.f, skidCooldown - dt);
    float hs = std::sqrt(p.vel.x * p.vel.x + p.vel.z * p.vel.z);
    if (grounded && len > 0 && skidCooldown <= 0.f && hs > 3.f * std::sqrt(scale)
        && mx * p.vel.x + mz * p.vel.z < -0.5f * hs) {
        ev.skid = true;
        ev.skidDir = { p.vel.x / hs, 0.f, p.vel.z / hs };
        skidCooldown = 0.3f;
    }
    // Inertie : on accelere vers la vitesse voulue au lieu d'y sauter d'un coup
    float rate = grounded ? (len > 0 ? kGroundAccel : kGroundDecel) : (len > 0 ? kAirAccel : kAirDecel);
    approach(p.vel, mx * speed, mz * speed, rate * dt);

    // Saut (toujours a l'oppose de la gravite), avec coyote time et appui memorise
    float up = w.gravity >= 0 ? 1.f : -1.f;
    airTime = grounded ? 0.f : airTime + dt;
    if (up != lastUp) { airTime = kCoyoteTime; jumping = false; lastUp = up; }   // gravite retournee : pas de saut "fantome"
    jumpBuffer = in.jumpPressed ? kJumpBuffer : std::fmax(0.f, jumpBuffer - dt);
    if (jumpBuffer > 0.f && airTime < kCoyoteTime) {
        p.vel.y = up * std::sqrt(2.f * std::fabs(w.gravity) * kJumpHeight * scale);
        jumpBuffer = 0.f;
        airTime = kCoyoteTime;   // un seul saut par contact au sol
        jumping = true;
        jumpTime = 0.f;
        squash = 0.22f; squashVel = 0.f;
        ev.jumped = true;
        playSfx(SFX_JUMP);
    }
    jumpTime += dt;

    // Mouvement en sous-pas : meme apres un a-coup (boss : dt jusqu'a 0,1 s), pas de traversee des dalles fines
    bool wasGrounded = grounded;
    float fallSpeed = 0.f;   // vitesse de chute au moment de toucher le sol
    bonkSpeed = 0.f;
    int steps = std::max(1, (int)std::ceil(dt / kMaxStep - 0.01f));
    float h = dt / steps;
    for (int i = 0; i < steps; ++i) {
        if (p.vel.y * up <= 0.f) jumping = false;
        // Espace relache en montee : la gravite s'alourdit, le saut est plus court
        bool shortJump = jumping && jumpTime > kMinJumpTime && !in.jumpDown;
        float g = w.gravity * (shortJump ? kJumpReleaseGravity : 1.f);
        p.vel.y -= g * h;
        if (p.vel.y > kMaxFall) p.vel.y = kMaxFall;
        if (p.vel.y < -kMaxFall) p.vel.y = -kMaxFall;

        bool before = grounded;
        float falling = -p.vel.y * up;
        grounded = false;
        moveAxis(w, 0, p.vel.x * h, true);
        moveAxis(w, 2, p.vel.z * h, true);
        contactCount = 0;
        moveAxis(w, 1, p.vel.y * h);
        if (grounded && !before) fallSpeed = std::fmax(fallSpeed, falling);
        // Ressort sous les pieds : renvoye vers le "haut" de la gravite, a hauteur fixe (plus haut si Espace
        // est tenu), quelle que soit la taille du lutin. Pas de saut "coyote" en plus.
        for (int c = 0; c < contactCount && grounded; ++c) {
            float rise = springBounce(w, *contacts[c], up, in.jumpDown);
            if (rise <= 0.f) continue;
            p.vel.y = up * std::sqrt(2.f * std::fabs(w.gravity) * rise);
            grounded = false;
            jumping = false;   // gravite normale pendant la montee : hauteur exacte
            airTime = kCoyoteTime;
            jumpBuffer = 0.f;
            fallSpeed = 0.f;   // pas d'atterrissage (poussiere, son) : c'est un rebond
            squash = 0.3f; squashVel = 0.f;
            ev.jumped = true;
        }
    }

    if (grounded && !wasGrounded && fallSpeed > 2.f) {
        ev.landed = true;
        ev.impact = fallSpeed;
        float vol = std::fmin(1.f, 0.6f + fallSpeed / 25.f);    // plus fort apres une grosse chute
        if (isOnSnow(w)) {
            playSnowStep(vol);
            Vec3 feet = { p.pos.x, p.pos.y - p.size.y / 2, p.pos.z };
            addFootprint(feet, facing, 0);
            addFootprint(feet, facing, 1);
        } else {
            playFootstep(vol);
        }
        squash = -std::fmin(0.35f, fallSpeed / 45.f);
        squashVel = 0.f;
    }
    if (bonkSpeed > 1.5f) {   // tete cognee : le lutin s'ecrase (la collision, elle, ne change pas)
        ev.bonk = true;
        squash = -0.18f;
        squashVel = 0.f;
    }
    float hspeed = std::sqrt(p.vel.x * p.vel.x + p.vel.z * p.vel.z);
    // Appuis de pied cales sur l'animation de course : deux par cycle (frames 0 et 4)
    int footfall = (int)(animTime * kRunAnim.fps / (kRunAnim.frames / 2));
    if (grounded && moving && hspeed > 2.f * std::sqrt(scale)) {
        if (footfall != lastFootfall) {
            ev.footstep = true;
            if (isOnSnow(w)) {   // crissement + empreinte du pied qui se pose (alternance gauche / droite)
                playSnowStep();
                addFootprint({ p.pos.x, p.pos.y - p.size.y / 2, p.pos.z }, facing, footfall & 1);
            } else {
                playFootstep();
            }
        }
    }
    lastFootfall = footfall;

    // Ressort d'ecrasement / etirement du sprite (dessin seulement) : en l'air il vise un etirement qui
    // suit la vitesse verticale (allonge en chute rapide, rond au sommet du saut)
    float stretch = grounded ? 0.f : std::clamp((std::fabs(p.vel.y) - 4.f) / 40.f, 0.f, kFallStretch);
    squashVel += (-220.f * (squash - stretch) - 16.f * squashVel) * dt;
    squash += squashVel * dt;
    appear = std::fmin(1.f, appear + dt / kAppearTime);
    // Cadeau porte : ressort qui traine un peu derriere le lutin (balance au depart et a l'arret)
    Vector3 swayTarget = { -p.vel.x * kGiftLag, 0.f, -p.vel.z * kGiftLag };
    giftSwayVel.x += (kGiftSpring * (swayTarget.x - giftSway.x) - kGiftDamping * giftSwayVel.x) * dt;
    giftSwayVel.z += (kGiftSpring * (swayTarget.z - giftSway.z) - kGiftDamping * giftSwayVel.z) * dt;
    giftSway.x += giftSwayVel.x * dt;
    giftSway.z += giftSwayVel.z * dt;
    if (shownHeight <= 0.f) shownHeight = p.size.y;
    shownHeight += (p.size.y - shownHeight) * (1.f - std::exp(-kResizeSpeed * dt));

    if (in.interact) interact(w, ev);
    return ev;
}

void loadPlayer()
{
    for (int d = 0; d < DIR_COUNT; ++d) sheets[d] = loadSpriteSheet(kSheetPaths[d], kSheetCols, kSheetRows);
}

void unloadPlayer()
{
    for (SpriteSheet& sh : sheets) unloadSpriteSheet(sh);
}

namespace {
float easeOutBack(float t)
{
    const float c = 1.7f;
    float u = t - 1.f;
    return 1.f + (c + 1.f) * u * u * u + c * u * u;
}
}

// Le sprite est une image plate : droite, on la voit par la tranche quand la camera plonge
// (lutin ecrase). Il s'incline donc vers la camera a mesure qu'elle regarde vers le bas.
constexpr float kTiltStart = 0.35f;   // rad de plongee (20 deg) : debut de l'inclinaison
constexpr float kTiltFull = 1.f;      // rad (57 deg) : sprite entierement face a la camera

// "Haut" du sprite : vertical (cote gravite), incline vers la camera quand elle plonge
Vector3 spriteUp(const Camera3D& cam, float up)
{
    Vector3 f = { cam.target.x - cam.position.x, cam.target.y - cam.position.y, cam.target.z - cam.position.z };
    float fl = std::sqrt(f.x * f.x + f.y * f.y + f.z * f.z);
    if (fl <= 0.f) return { 0.f, up, 0.f };
    f = { f.x / fl, f.y / fl, f.z / fl };
    float down = -f.y * up;                                  // > 0 : la camera regarde vers les pieds
    float k = (std::asin(down < -1 ? -1 : down > 1 ? 1 : down) - kTiltStart) / (kTiltFull - kTiltStart);
    k = k < 0 ? 0 : k > 1 ? 1 : k;
    if (k <= 0.f) return { 0.f, up, 0.f };
    // Haut perpendiculaire a la vue (face camera), puis melange avec la verticale
    Vector3 o = { -f.x * (f.y * up), up - f.y * (f.y * up), -f.z * (f.y * up) };
    Vector3 u = { o.x * k, up * (1.f - k) + o.y * k, o.z * k };
    float ul = std::sqrt(u.x * u.x + u.y * u.y + u.z * u.z);
    return ul > 0.f ? Vector3{ u.x / ul, u.y / ul, u.z / ul } : Vector3{ 0.f, up, 0.f };
}

namespace {
Camera3D lastCam{};      // camera du dernier drawPlayer (pour les fantomes dessines par les glitchs)
bool haveCam = false;
}

void drawPlayer(const World& w, const Camera3D& cam)
{
    lastCam = cam;
    haveCam = true;
    const Entity& p = w.player;
    Vector3 c = { p.pos.x, p.pos.y, p.pos.z };
    float up = w.gravity >= 0 ? 1.f : -1.f;
    float scale = p.size.y / kBaseHeight;
    // Avant et droite de l'ecran (camera roulee comprise : marche aussi camera retournee)
    Vector3 f = { cam.target.x - cam.position.x, cam.target.y - cam.position.y, cam.target.z - cam.position.z };
    Vector3 r = { f.y * cam.up.z - f.z * cam.up.y, f.z * cam.up.x - f.x * cam.up.z, f.x * cam.up.y - f.y * cam.up.x };
    // Le lutin penche dans le sens ou il court, vu de la camera : haut du sprite decale vers la droite de l'ecran
    static float lean = 0.f;
    // Norme complete (pas seulement horizontale) : pendant le roulis de la camera (gravite qui s'inverse),
    // la droite de l'ecran passe par la verticale ; le penche s'annule alors au lieu de sauter de cote
    float rl = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
    Vector3 rHat = rl > 0.f ? Vector3{ r.x / rl, 0.f, r.z / rl } : Vector3{ 0.f, 0.f, 0.f };
    float lateral = (p.vel.x * rHat.x + p.vel.z * rHat.z) / (kSpeed * std::sqrt(scale));
    lean += (std::clamp(lateral, -1.f, 1.f) * kLean - lean) * (1.f - std::exp(-12.f * std::fmin(GetFrameTime(), 0.1f)));
    Vector3 sUp = spriteUp(cam, up);
    sUp = { sUp.x + rHat.x * lean, sUp.y, sUp.z + rHat.z * lean };
    float sl = std::sqrt(sUp.x * sUp.x + sUp.y * sUp.y + sUp.z * sUp.z);
    sUp = { sUp.x / sl, sUp.y / sl, sUp.z / sl };
    drawShadow(w);
    // Camera collee au lutin (piece etroite) : pas de sprite geant et flou plein ecran (ombre et cadeau restent)
    float cx = cam.position.x - c.x, cy = cam.position.y - c.y, cz = cam.position.z - c.z;
    bool tooClose = cx * cx + cy * cy + cz * cz < kNearCamera * kNearCamera * scale * scale;
    if (!w.texturesVisible) {
        // Glitch textures : plus de sprite, juste la boite de collision
        DrawCubeWires(c, p.size.x, p.size.y, p.size.z, { 255, 110, 110, 255 });
    } else if (!tooClose) {
        // Planche selon la direction du lutin vue depuis la camera (marche aussi camera retournee)
        float dx = std::sin(facing), dz = std::cos(facing);
        float away = dx * f.x + dz * f.z, toRight = dx * r.x + dz * r.z;
        float m = std::sqrt(away * away + toRight * toRight);
        if (m > 0) { away /= m; toRight /= m; }
        Dir dir = std::fabs(away) >= std::fabs(toRight) ? (away > 0 ? DIR_BACK : DIR_FACE)
                                                        : (toRight > 0 ? DIR_RIGHT : DIR_LEFT);
        // Marge : on ne change de planche que si la nouvelle direction l'emporte nettement
        // (pas de clignotement face / profil quand on court en diagonale)
        auto score = [&](Dir d) {
            return d == DIR_BACK ? away : d == DIR_FACE ? -away : d == DIR_RIGHT ? toRight : -toRight;
        };
        Dir shownDir = (Dir)shownDirIndex;
        if (dir != shownDir && score(dir) < score(shownDir) + kDirMargin) dir = shownDir;
        shownDirIndex = dir;

        int row = kRowIdle, col = spriteAnimFrame(kIdleAnim, animTime);
        if (!grounded) {
            // Frame de saut d'apres la vitesse verticale : 1 = impulsion ... 6 = reception
            row = kRowJump;
            float v0 = std::sqrt(2.f * std::fabs(w.gravity) * kJumpHeight * p.size.y / kBaseHeight);
            float t = v0 > 0 ? (v0 - p.vel.y * up) / (2.f * v0) : 0.5f;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            col = 1 + (int)(t * 5.f + 0.5f);
            // Longue chute : pose de chute tenue, reception (jambes tendues) seulement juste avant le sol
            if (col == 6) {
                Landing land;
                float feetY = c.y - up * p.size.y / 2;
                if (!landingBelow(w, feetY, land) || (feetY - land.surface) * up > kLandPose * scale) col = 5;
            }
        } else if (moving) {
            row = kRowRun;
            col = spriteAnimFrame(kRunAnim, animTime);
        }
        Vector3 feet = { c.x, c.y - up * p.size.y / 2, c.z };
        // Ecrasement / etirement autour des pieds (le volume reste a peu pres constant),
        // materialisation (petit rebond) et taille qui suit SCALE_NOT_FOUND en douceur
        float grow = easeOutBack(appear);
        float sy = (1.f + squash) * grow, sxz = (1.f - squash * 0.6f) * (appear < 1.f ? 2.f - grow : 1.f);
        Color tint = WHITE;
        if (w.noclip) {
            // COLLISION_NOT_FOUND : lutin fantome qui gresille
            tint = { 140, 255, 255, 255 };
            if (GetRandomValue(0, 99) < 8) feet.x += GetRandomValue(-10, 10) / 100.f;
        }
        bool hidden = (w.noclip && GetRandomValue(0, 99) < 6) || (appear < 1.f && GetRandomValue(0, 99) < 25);
        rlPushMatrix();
        rlTranslatef(feet.x, feet.y, feet.z);
        rlScalef(sxz, sy, sxz);
        rlTranslatef(-feet.x, -feet.y, -feet.z);
        if (!hidden) drawSpriteBillboard(cam, sheets[dir], col, row, feet, shownHeight, sUp, tint);
        rlPopMatrix();
    }

    if (w.carryingGift) {
        // Au-dessus de la tete, en suivant l'inclinaison du sprite, a la taille affichee du lutin
        // (miniature : petit cadeau, qui retrecit en douceur avec lui)
        float h = shownHeight > 0.f ? shownHeight : p.size.y;
        float k = h / kBaseHeight;
        float above = h * (1.f + squash) + 0.35f * k;
        if (grounded && moving) above += 0.05f * k * std::fabs(std::sin(animTime * kRunAnim.fps * PI / 4.f));   // rebond a chaque pas
        Vector3 feet = { c.x, c.y - up * p.size.y / 2, c.z };
        Vector3 head = { feet.x + sUp.x * above + giftSway.x, feet.y + sUp.y * above, feet.z + sUp.z * above + giftSway.z };
        if (w.texturesVisible) {
            rlPushMatrix();
            rlTranslatef(head.x, head.y, head.z);
            rlScalef(k, k, k);
            rlTranslatef(-head.x, -head.y, -head.z);
            drawGift(cam, carriedGift, head, sUp);
            rlPopMatrix();
        } else {
            DrawCubeWires({ head.x, head.y + up * 0.25f * k, head.z }, 0.5f * k, 0.5f * k, 0.5f * k, LIME);
        }
    }
}

void drawPlayerGhost(const World& w, Vec3 pos, Color tint, const GhostPose& pose)
{
    const Entity& p = w.player;
    float up = pose.up != 0.f ? (pose.up > 0.f ? 1.f : -1.f) : (w.gravity >= 0 ? 1.f : -1.f);
    float size = pose.height > 0.f ? pose.height / p.size.y : 1.f;   // boite a la taille de la silhouette
    if (!haveCam || !w.texturesVisible) {
        DrawCubeWires({ pos.x, pos.y, pos.z }, p.size.x * size, p.size.y * size, p.size.z * size, tint);
        return;
    }
    // Le shader des sprites jette les pixels a moins de 50 % d'opacite : on garde l'opacite pleine et
    // l'alpha demande assombrit la teinte (en melange additif, plus sombre = plus transparent)
    float k = tint.a / 255.f;
    tint = { (unsigned char)(tint.r * k), (unsigned char)(tint.g * k), (unsigned char)(tint.b * k), 255 };
    Vector3 feet = { pos.x, pos.y - up * p.size.y * size / 2, pos.z };
    float height = pose.height > 0.f ? pose.height : shownHeight > 0.f ? shownHeight : p.size.y;
    Dir dir = DIR_FACE;
    int row = kRowIdle, col = spriteAnimFrame(kIdleAnim, animTime);
    if (pose.turned) {
        // Planche selon la direction de la silhouette vue depuis la camera (comme drawPlayer)
        const Camera3D& cam = lastCam;
        Vector3 f = { cam.target.x - cam.position.x, cam.target.y - cam.position.y, cam.target.z - cam.position.z };
        Vector3 r = { f.y * cam.up.z - f.z * cam.up.y, f.z * cam.up.x - f.x * cam.up.z, f.x * cam.up.y - f.y * cam.up.x };
        float dx = std::sin(pose.facing), dz = std::cos(pose.facing);
        float away = dx * f.x + dz * f.z, toRight = dx * r.x + dz * r.z;
        dir = std::fabs(away) >= std::fabs(toRight) ? (away > 0 ? DIR_BACK : DIR_FACE) : (toRight > 0 ? DIR_RIGHT : DIR_LEFT);
        col = spriteAnimFrame(kIdleAnim, pose.clock);
        if (pose.airborne) {
            // 1 = impulsion ... 5 = chute (vitesse d'un saut complet a taille normale : environ 7,5 m/s)
            row = kRowJump;
            float t = std::clamp(0.5f - pose.vy / 15.f, 0.f, 1.f);
            col = 1 + (int)(t * 4.f + 0.5f);
        } else if (pose.running) {
            row = kRowRun;
            col = spriteAnimFrame(kRunAnim, pose.clock);
        }
    }
    drawSpriteBillboard(lastCam, sheets[dir], col, row, feet, height, { 0.f, up, 0.f }, tint);
}
