#include "player/player.hpp"
#include "ui/ui.hpp"
#include "level/level.hpp"
#include "utils/spritesheet.hpp"
#include "raylib.h"
#include "rlgl.h"
#include <algorithm>
#include <cmath>

namespace {
// --- Reglages du lutin ---
constexpr float kSpeed = 6.f;          // m/s
constexpr float kJumpHeight = 1.4f;    // m, quelle que soit l'intensite de la gravite
constexpr float kBaseHeight = 1.2f;    // taille normale du lutin (SCALE_NOT_FOUND la change)
constexpr float kMaxFall = 30.f;       // m/s
constexpr float kPickupRange = 1.5f;   // m
constexpr float kEps = 0.001f;
constexpr float kGroundAccel = 70.f;  // m/s^2 : demarrage et arret nets mais pas instantanes
constexpr float kAirAccel = 30.f;     // controle en l'air plus doux
constexpr float kCoyoteTime = 0.1f;   // s : on peut encore sauter juste apres avoir quitte un bord
constexpr float kJumpBuffer = 0.12f;  // s : saut appuye un peu avant d'atterrir, garde en memoire
constexpr float kJumpCut = 0.45f;     // relacher Espace en montant coupe le saut (saut court)
constexpr float kStepInterval = 0.22f;// s entre deux nuages de poussiere en courant
constexpr float kTurnSpeed = 20.f;     // rotation du lutin (1/s)
constexpr float kCorner = 0.22f;       // m : la tete qui accroche un bord de moins que ca glisse a cote
constexpr float kGiftSpring = 140.f;   // cadeau porte : raideur et amortissement du balancement
constexpr float kGiftDamping = 9.f;
constexpr float kGiftLag = 0.035f;     // s de retard du cadeau sur le lutin
constexpr float kStep = 0.3f;         // petite marche franchie sans sauter (bord d'une plateforme mobile)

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
bool moving = false;
int carriedGift = 0;    // modele (Entity::model) du cadeau porte
float facing = 0.f;     // direction du lutin (radians, 0 = +z)
float animTime = 0.f;   // temps passe dans l'animation courante
float coyote = 0.f, jumpBuffer = 0.f, stepTimer = 0.f;
bool jumpHeld = false;  // Espace encore tenu depuis le saut
float squash = 0.f, squashVel = 0.f;   // > 0 etire, < 0 ecrase (ressort)
float shownHeight = 0.f;   // taille affichee : suit la vraie taille en douceur (SCALE_NOT_FOUND)
Vector3 giftSway{}, giftSwayVel{};   // decalage du cadeau porte (inertie)
float appear = 1.f;        // 0 -> 1 : le lutin se materialise (debut de niveau, reapparition)
constexpr float kDirMargin = 0.25f;
int shownDirIndex = 0;     // planche affichee (voir drawPlayer)
constexpr float kAppearTime = 0.45f;
constexpr float kResizeSpeed = 14.f;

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
    float* pp = axis == 0 ? &p.pos.x : axis == 1 ? &p.pos.y : &p.pos.z;
    *pp += delta;
    if (canStep && stepUp(w)) return;
    if (axis == 1 && delta * (w.gravity >= 0 ? 1.f : -1.f) > 0.f) {
        for (const Entity& e : w.entities)
            if (blocks(w, e) && overlaps(p, e) && cornerNudge(w, e)) return;
    }
    for (const Entity& e : w.entities) {
        if (!blocks(w, e) || !overlaps(p, e)) continue;
        float ep = axis == 0 ? e.pos.x : axis == 1 ? e.pos.y : e.pos.z;
        float half = ((axis == 0 ? e.size.x + p.size.x : axis == 1 ? e.size.y + p.size.y : e.size.z + p.size.z)) / 2;
        bool before = *pp < ep;
        *pp = before ? ep - half - kEps : ep + half + kEps;
        if (axis == 0) p.vel.x = 0;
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
}

bool canPickup(const World& w) { return !w.carryingGift && giftInReach(w) >= 0; }
bool canDeliver(const World& w) { return w.carryingGift && chimneyInReach(w) >= 0; }

namespace {
bool stuck(const World& w)
{
    for (const Entity& e : w.entities)
        if (blocks(w, e) && overlaps(w.player, e)) return true;
    return false;
}
}

void unstickPlayer(World& w)
{
    if (!stuck(w)) return;
    // Cherche la position libre la plus proche : d'abord vers le "haut" de la gravite, puis autour
    Vec3 start = w.player.pos;
    float up = w.gravity >= 0 ? 1.f : -1.f;
    for (float r = 0.1f; r <= 3.f; r += 0.1f) {
        const float dirs[][3] = { { 0, up, 0 }, { 1, 0, 0 }, { -1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 },
                                  { 0.7f, 0, 0.7f }, { -0.7f, 0, 0.7f }, { 0.7f, 0, -0.7f }, { -0.7f, 0, -0.7f },
                                  { 0, -up, 0 } };
        for (auto& d : dirs) {
            w.player.pos = { start.x + d[0] * r, start.y + d[1] * r, start.z + d[2] * r };
            if (!stuck(w)) return;
        }
    }
    w.player.pos = start;   // rien trouve : on laisse la physique faire
}

void resetPlayerMotion()
{
    coyote = jumpBuffer = stepTimer = 0.f;
    jumpHeld = false;
    squash = squashVel = 0.f;
    appear = 0.f;
    giftSway = giftSwayVel = {};
}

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
    float speedRatio = std::sqrt(p.vel.x * p.vel.x + p.vel.z * p.vel.z) / (kSpeed * std::sqrt(scale));
    animTime += moving && grounded ? dt * std::clamp(speedRatio, 0.35f, 1.f) : dt;
    // Acceleration vers la vitesse voulue (plus douce en l'air)
    float accel = (grounded ? kGroundAccel : kAirAccel) * std::sqrt(scale) * dt;
    auto approach = [accel](float v, float target) {
        return v < target ? std::fmin(v + accel, target) : std::fmax(v - accel, target);
    };
    p.vel.x = approach(p.vel.x, mx * kSpeed * std::sqrt(scale));
    p.vel.z = approach(p.vel.z, mz * kSpeed * std::sqrt(scale));

    // Gravite et saut (le saut part toujours a l'oppose de la gravite)
    float up = w.gravity >= 0 ? 1.f : -1.f;
    coyote = grounded ? kCoyoteTime : coyote - dt;
    jumpBuffer = in.jumpPressed ? kJumpBuffer : jumpBuffer - dt;
    if (jumpBuffer > 0.f && coyote > 0.f) {
        p.vel.y = up * std::sqrt(2.f * std::fabs(w.gravity) * kJumpHeight * scale);
        jumpBuffer = coyote = 0.f;
        jumpHeld = true;
        squash = 0.22f; squashVel = 0.f;
        ev.jumped = true;
        playSfx(SFX_JUMP);
    }
    if (jumpHeld && (!in.jumpDown || p.vel.y * up <= 0.f)) {
        if (p.vel.y * up > 0.f) p.vel.y *= kJumpCut;   // saut court
        jumpHeld = false;
    }
    p.vel.y -= w.gravity * dt;
    if (p.vel.y > kMaxFall) p.vel.y = kMaxFall;
    if (p.vel.y < -kMaxFall) p.vel.y = -kMaxFall;

    bool wasGrounded = grounded;
    float fallSpeed = -p.vel.y * up;
    grounded = false;
    moveAxis(w, 0, p.vel.x * dt, true);
    moveAxis(w, 2, p.vel.z * dt, true);
    moveAxis(w, 1, p.vel.y * dt);

    if (grounded && !wasGrounded && fallSpeed > 2.f) {
        ev.landed = true;
        ev.impact = fallSpeed;
        squash = -std::fmin(0.35f, fallSpeed / 45.f);
        squashVel = 0.f;
    }
    float hspeed = std::sqrt(p.vel.x * p.vel.x + p.vel.z * p.vel.z);
    if (grounded && hspeed > 2.f * std::sqrt(scale)) {
        stepTimer -= dt;
        if (stepTimer <= 0.f) { ev.footstep = true; stepTimer = kStepInterval; }
    } else {
        stepTimer = 0.f;
    }

    // Ressort d'ecrasement / etirement du sprite
    squashVel += (-220.f * squash - 16.f * squashVel) * dt;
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
// Ombre ronde sur la surface visible la plus proche, du cote de la gravite
void drawShadow(const World& w)
{
    const Entity& p = w.player;
    float up = w.gravity >= 0 ? 1.f : -1.f;
    float feet = p.pos.y - up * p.size.y / 2;
    float best = 1e9f, surface = 0.f;
    for (const Entity& e : w.entities) {
        if (!e.solid || (!e.visible && w.texturesVisible)) continue;   // ne trahit pas les plateformes cachees
        if (std::fabs(p.pos.x - e.pos.x) * 2 > e.size.x || std::fabs(p.pos.z - e.pos.z) * 2 > e.size.z) continue;
        float top = e.pos.y + up * e.size.y / 2;
        float dist = (feet - top) * up;
        if (dist < -0.05f || dist > 25.f || dist >= best) continue;
        best = dist;
        surface = top;
    }
    if (best > 25.f) return;
    float r = p.size.x * 0.75f / (1.f + best * 0.15f);
    unsigned char a = (unsigned char)(150.f / (1.f + best * 0.25f));
    Vector3 at = { p.pos.x, surface + up * 0.02f, p.pos.z };
    DrawCylinder(at, r, r, 0.01f, 20, { 0, 0, 0, a });
    DrawCylinder(at, r * 0.6f, r * 0.6f, 0.012f, 20, { 0, 0, 0, (unsigned char)(a / 2) });
}

float easeOutBack(float t)
{
    const float c = 1.7f;
    float u = t - 1.f;
    return 1.f + (c + 1.f) * u * u * u + c * u * u;
}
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
        if (!hidden) drawSpriteBillboard(cam, sheets[dir], col, row, feet, shownHeight, { 0.f, up, 0.f }, tint);
        rlPopMatrix();
    }

    if (w.carryingGift) {
        Vector3 head = { c.x + giftSway.x, c.y + up * (p.size.y / 2 * (1.f + squash) * 2.f - p.size.y / 2 + 0.35f),
                         c.z + giftSway.z };
        if (w.texturesVisible) drawGift(cam, carriedGift, head, { 0.f, up, 0.f });
        else DrawCubeWires({ head.x, head.y + up * 0.25f, head.z }, 0.5f, 0.5f, 0.5f, LIME);
    }
}
