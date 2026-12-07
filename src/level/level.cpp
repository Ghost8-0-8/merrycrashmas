#include "level/level.hpp"
#include "raylib.h"

namespace {
// --- Dimensions de l'atelier (metres) ---
constexpr float kHalfX = 15.f;   // largeur 30 m
constexpr float kHalfZ = 10.f;   // profondeur 20 m
constexpr float kHeight = 8.f;   // hauteur sous plafond
constexpr float kThick = 1.f;    // epaisseur des murs, sol, plafond

Entity box(Kind kind, Vec3 pos, Vec3 size)
{
    Entity e;
    e.kind = kind;
    e.pos = pos;
    e.size = size;
    e.solid = (kind == Kind::Floor || kind == Kind::Wall || kind == Kind::Reindeer);
    return e;
}

Entity gift(float x, float y, float z) { return box(Kind::Gift, { x, y + 0.25f, z }, { 0.5f, 0.5f, 0.5f }); }

// Positions de depart des cadeaux (sol), y = dessus du support
const Vec3 kGiftSpawns[] = {
    { -10.f, 0.f, 6.f }, { -11.f, 0.f, 7.f }, { -9.f, 0.f, 7.5f },   // pile pres de l'entree
    {  12.f, 0.f, -7.f }, { 13.f, 0.f, -5.f }, { 11.f, 0.f, -8.5f }, // reserve fermee : il faut traverser les murs
};

Color colorOf(Kind k)
{
    switch (k) {
    case Kind::Floor:    return { 90, 60, 40, 255 };
    case Kind::Wall:     return { 150, 120, 90, 255 };
    case Kind::Gift:     return { 40, 200, 90, 255 };
    case Kind::Chimney:  return { 200, 50, 40, 160 };
    case Kind::Reindeer: return { 140, 90, 50, 255 };
    }
    return MAGENTA;
}
}

void buildWorkshop(World& w)
{
    auto& E = w.entities;
    E.clear();

    // Sol et plafond
    E.push_back(box(Kind::Floor, { 0, -kThick / 2, 0 }, { 2 * kHalfX, kThick, 2 * kHalfZ }));
    E.push_back(box(Kind::Floor, { 0, kHeight + kThick / 2, 0 }, { 2 * kHalfX, kThick, 2 * kHalfZ }));

    // Murs exterieurs
    E.push_back(box(Kind::Wall, { -kHalfX - kThick / 2, kHeight / 2, 0 }, { kThick, kHeight, 2 * kHalfZ }));
    E.push_back(box(Kind::Wall, {  kHalfX + kThick / 2, kHeight / 2, 0 }, { kThick, kHeight, 2 * kHalfZ }));
    E.push_back(box(Kind::Wall, { 0, kHeight / 2, -kHalfZ - kThick / 2 }, { 2 * kHalfX, kHeight, kThick }));
    E.push_back(box(Kind::Wall, { 0, kHeight / 2,  kHalfZ + kThick / 2 }, { 2 * kHalfX, kHeight, kThick }));

    // Reserve fermee (coin x+, z-) : sans porte, accessible seulement en noclip
    E.push_back(box(Kind::Wall, { 9.5f, kHeight / 2, -6.5f }, { 0.5f, kHeight, 7.f }));
    E.push_back(box(Kind::Wall, { 12.25f, kHeight / 2, -3.25f }, { 5.5f, kHeight, 0.5f }));

    // Etablis et etageres (plateformes)
    E.push_back(box(Kind::Wall, { -4.f, 0.5f, 0.f }, { 4.f, 1.f, 2.f }));      // etabli
    E.push_back(box(Kind::Wall, { 0.f, 1.5f, -6.f }, { 3.f, 3.f, 2.f }));      // pile de caisses
    E.push_back(box(Kind::Wall, { 4.f, 3.f, 4.f }, { 2.f, 0.4f, 6.f }));       // etagere haute
    E.push_back(box(Kind::Wall, { -8.f, 2.f, -6.f }, { 3.f, 0.4f, 3.f }));     // mezzanine basse

    // Cheminees (zones de livraison)
    E.push_back(box(Kind::Chimney, { -14.f, 1.f, -9.f }, { 1.5f, 2.f, 1.5f }));          // au sol, facile
    E.push_back(box(Kind::Chimney, { 4.f, 4.2f, 6.f }, { 1.5f, 2.f, 1.5f }));            // sur l'etagere haute
    E.push_back(box(Kind::Chimney, { 0.f, kHeight - 1.f, 8.f }, { 2.f, 2.f, 2.f }));     // au plafond : gravite inversee

    for (const Vec3& s : kGiftSpawns) E.push_back(gift(s.x, s.y, s.z));

    w.player = Entity{};
    w.player.kind = Kind::Reindeer;   // sans importance pour le lutin
    w.player.pos = { -10.f, 0.6f, 2.f };
    w.player.size = { 0.6f, 1.2f, 0.6f };
    w.carryingGift = false;
}

void respawnGiftsIfNone(World& w)
{
    if (w.carryingGift) return;
    for (const Entity& e : w.entities)
        if (e.kind == Kind::Gift) return;
    for (const Vec3& s : kGiftSpawns) w.entities.push_back(gift(s.x, s.y, s.z));
}

void drawLevel(const World& w)
{
    for (const Entity& e : w.entities) {
        if (!e.visible) continue;
        Vector3 p = { e.pos.x, e.pos.y, e.pos.z };
        Color c = colorOf(e.kind);
        if (!w.texturesVisible) {
            // Glitch textures : plus que des aretes
            DrawCubeWires(p, e.size.x, e.size.y, e.size.z, LIME);
            continue;
        }
        if (e.kind == Kind::Chimney) {
            DrawCube(p, e.size.x, e.size.y, e.size.z, c);
            DrawCubeWires(p, e.size.x, e.size.y, e.size.z, ORANGE);
            continue;
        }
        DrawCube(p, e.size.x, e.size.y, e.size.z, c);
        DrawCubeWires(p, e.size.x, e.size.y, e.size.z, ColorBrightness(c, -0.4f));
    }
}
