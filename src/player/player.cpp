#include "player/player.hpp"
#include "ui/ui.hpp"
#include "level/level.hpp"
#include "utils/spritesheet.hpp"
#include "raylib.h"
#include <algorithm>
#include <cmath>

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
    p.pos.y += up * (rise + kEps);
    for (const Entity& e : w.entities)
        if (blocks(w, e) && overlaps(p, e)) { p.pos.y -= up * (rise + kEps); return false; }
    return true;
}

// Deplace sur un axe puis repousse hors des solides. axis : 0 = x, 1 = y, 2 = z
void moveAxis(World& w, int axis, float delta, bool canStep = false)
{
    Entity& p = w.player;
    const Entity prev = p;   // position avant ce pas
    float* pp = axis == 0 ? &p.pos.x : axis == 1 ? &p.pos.y : &p.pos.z;
    *pp += delta;
    if (canStep && stepUp(w)) return;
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
            if ((w.gravity >= 0) == obstacleBelow) grounded = true;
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

void interact(World& w)
{
    if (!w.carryingGift) {
        int i = giftInReach(w);
        if (i < 0) return;
        carriedGift = w.entities[i].model;
        w.entities.erase(w.entities.begin() + i);
        w.carryingGift = true;
        playSfx(SFX_PICKUP);
        return;
    }
    int c = chimneyInReach(w);
    if (c >= 0) {
        w.entities[c].used = true;   // une seule livraison par cheminee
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

// Ombre sous le lutin, projetee dans le sens de la gravite sur la surface ou il retomberait
void drawShadow(const World& w)
{
    const Entity& p = w.player;
    float up = w.gravity >= 0 ? 1.f : -1.f;
    float feet = p.pos.y - up * p.size.y / 2;
    bool found = false;
    float surface = 0.f;
    for (const Entity& e : w.entities) {
        if (!receivesShadow(w, e)) continue;
        if (std::fabs(p.pos.x - e.pos.x) * 2 > e.size.x || std::fabs(p.pos.z - e.pos.z) * 2 > e.size.z) continue;
        float s = e.pos.y + up * e.size.y / 2;               // face tournee vers le lutin
        if ((feet - s) * up < -kShadowTolerance) continue;   // surface pas sous les pieds
        if (!found || (s - surface) * up > 0) { surface = s; found = true; }
    }
    if (!found) return;   // au-dessus du vide : pas d'ombre
    float t = std::fmax(0.f, (feet - surface) * up) / kShadowMaxDist;
    if (t >= 1.f) return;
    float r = kShadowRadius * (p.size.y / kBaseHeight) * (1.f - 0.6f * t);
    unsigned char alpha = (unsigned char)(160.f * (1.f - t));
    Vector3 c = { p.pos.x, surface + up * 0.02f, p.pos.z };   // decalee pour ne pas clignoter avec la surface
    if (w.texturesVisible)
        DrawCylinder({ c.x, c.y - 0.005f, c.z }, r, r, 0.01f, 24, { 0, 0, 0, alpha });
    else
        DrawCircle3D(c, r, { 1.f, 0.f, 0.f }, 90.f, { 255, 255, 255, alpha });   // monde en fil de fer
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
}

bool canPickup(const World& w) { return !w.carryingGift && giftInReach(w) >= 0; }
bool canDeliver(const World& w) { return w.carryingGift && chimneyInReach(w) >= 0; }

void updatePlayer(World& w, float dt, float camYaw, bool mirrored)
{
    Entity& p = w.player;

    // Entrees : ZQSD sur AZERTY = WASD (touches physiques), ou fleches
    float fwd = 0, side = 0;
    if (IsKeyDown(KEY_W) || IsKeyDown(KEY_UP)) fwd += 1;
    if (IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN)) fwd -= 1;
    if (IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) side += 1;
    if (IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT)) side -= 1;
    if (mirrored) side = -side;

    Vec3 forward = { std::sin(camYaw), 0, std::cos(camYaw) };
    Vec3 right = { -std::cos(camYaw), 0, std::sin(camYaw) };
    float mx = forward.x * fwd + right.x * side;
    float mz = forward.z * fwd + right.z * side;
    float len = std::sqrt(mx * mx + mz * mz);
    if (len > 0) {
        mx /= len; mz /= len;
        facing = std::atan2(mx, mz);
    }
    bool wasMoving = moving;
    moving = len > 0;
    if (moving != wasMoving) animTime = 0.f;
    animTime += dt;
    // Vitesse et saut proportionnels a la taille du lutin (miniature : petits pas, petits sauts)
    float scale = p.size.y / kBaseHeight;
    float speed = kSpeed * std::sqrt(scale);
    // Inertie : on accelere vers la vitesse voulue au lieu d'y sauter d'un coup
    float rate = grounded ? (len > 0 ? kGroundAccel : kGroundDecel) : (len > 0 ? kAirAccel : kAirDecel);
    approach(p.vel, mx * speed, mz * speed, rate * dt);

    // Saut (toujours a l'oppose de la gravite), avec coyote time et appui memorise
    float up = w.gravity >= 0 ? 1.f : -1.f;
    airTime = grounded ? 0.f : airTime + dt;
    if (up != lastUp) { airTime = kCoyoteTime; jumping = false; lastUp = up; }   // gravite retournee : pas de saut "fantome"
    jumpBuffer = IsKeyPressed(KEY_SPACE) ? kJumpBuffer : std::fmax(0.f, jumpBuffer - dt);
    if (jumpBuffer > 0.f && airTime < kCoyoteTime) {
        p.vel.y = up * std::sqrt(2.f * std::fabs(w.gravity) * kJumpHeight * scale);
        jumpBuffer = 0.f;
        airTime = kCoyoteTime;   // un seul saut par contact au sol
        jumping = true;
        jumpTime = 0.f;
        playSfx(SFX_JUMP);
    }
    jumpTime += dt;
    bool spaceHeld = IsKeyDown(KEY_SPACE);

    // Mouvement en sous-pas : meme apres un a-coup (dt jusqu'a 0,1 s), pas de traversee des dalles fines
    int steps = std::max(1, (int)std::ceil(dt / kMaxStep - 0.01f));
    float h = dt / steps;
    for (int i = 0; i < steps; ++i) {
        if (p.vel.y * up <= 0.f) jumping = false;
        // Espace relache en montee : la gravite s'alourdit, le saut est plus court
        bool shortJump = jumping && jumpTime > kMinJumpTime && !spaceHeld;
        float g = w.gravity * (shortJump ? kJumpReleaseGravity : 1.f);
        p.vel.y -= g * h;
        if (p.vel.y > kMaxFall) p.vel.y = kMaxFall;
        if (p.vel.y < -kMaxFall) p.vel.y = -kMaxFall;

        bool wasGrounded = grounded;
        grounded = false;
        moveAxis(w, 0, p.vel.x * h, wasGrounded);
        moveAxis(w, 2, p.vel.z * h, wasGrounded);
        moveAxis(w, 1, p.vel.y * h);
    }

    if (IsKeyPressed(KEY_E)) interact(w);
}

void loadPlayer()
{
    for (int d = 0; d < DIR_COUNT; ++d) sheets[d] = loadSpriteSheet(kSheetPaths[d], kSheetCols, kSheetRows);
}

void unloadPlayer()
{
    for (SpriteSheet& sh : sheets) unloadSpriteSheet(sh);
}

void drawPlayer(const World& w, const Camera3D& cam)
{
    const Entity& p = w.player;
    Vector3 c = { p.pos.x, p.pos.y, p.pos.z };
    float up = w.gravity >= 0 ? 1.f : -1.f;
    drawShadow(w);
    if (!w.texturesVisible) {
        // Glitch textures : plus de sprite, juste la boite de collision
        DrawCubeWires(c, p.size.x, p.size.y, p.size.z, MAROON);
    } else {
        // Planche selon la direction du lutin vue depuis la camera (marche aussi camera retournee)
        Vector3 f = { cam.target.x - cam.position.x, cam.target.y - cam.position.y, cam.target.z - cam.position.z };
        Vector3 r = { f.y * cam.up.z - f.z * cam.up.y, f.z * cam.up.x - f.x * cam.up.z, f.x * cam.up.y - f.y * cam.up.x };
        float dx = std::sin(facing), dz = std::cos(facing);
        float away = dx * f.x + dz * f.z, toRight = dx * r.x + dz * r.z;
        Dir dir = std::fabs(away) >= std::fabs(toRight) ? (away > 0 ? DIR_BACK : DIR_FACE)
                                                        : (toRight > 0 ? DIR_RIGHT : DIR_LEFT);

        int row = kRowIdle, col = spriteAnimFrame(kIdleAnim, animTime);
        if (!grounded) {
            // Frame de saut d'apres la vitesse verticale : 1 = impulsion ... 6 = reception
            row = kRowJump;
            float v0 = std::sqrt(2.f * std::fabs(w.gravity) * kJumpHeight * p.size.y / kBaseHeight);
            float t = v0 > 0 ? (v0 - p.vel.y * up) / (2.f * v0) : 0.5f;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            col = 1 + (int)(t * 5.f + 0.5f);
        } else if (moving) {
            row = kRowRun;
            col = spriteAnimFrame(kRunAnim, animTime);
        }
        Vector3 feet = { c.x, c.y - up * p.size.y / 2, c.z };
        drawSpriteBillboard(cam, sheets[dir], col, row, feet, p.size.y, { 0.f, up, 0.f });
    }

    if (w.carryingGift) {
        Vector3 head = { c.x, c.y + up * (p.size.y / 2 + 0.35f), c.z };
        if (w.texturesVisible) drawGift(cam, carriedGift, head, { 0.f, up, 0.f });
        else DrawCubeWires({ head.x, head.y + up * 0.25f, head.z }, 0.5f, 0.5f, 0.5f, LIME);
    }
}
