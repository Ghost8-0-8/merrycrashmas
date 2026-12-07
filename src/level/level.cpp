#include "level/level.hpp"
#include "raylib.h"
#include "utils/spritesheet.hpp"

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

// Cheminee = corps solide (collision) + zone de livraison de meme taille (dessinee)
void chimney(std::vector<Entity>& E, Vec3 pos, Vec3 size)
{
    Entity body = box(Kind::Wall, pos, size);
    body.visible = false;            // dessinee via la zone Chimney
    E.push_back(body);
    E.push_back(box(Kind::Chimney, pos, size));
}

// --- Cadeaux : planche de 6 x 4 modeles, un modele au hasard par cadeau (dans Entity::model) ---
constexpr int kGiftCols = 6, kGiftRows = 4;
constexpr float kGiftSpriteHeight = 0.6f;   // m, un peu plus que la boite de collision (0,5 m)
SpriteSheet giftSheet;

Entity gift(float x, float y, float z)
{
    Entity e = box(Kind::Gift, { x, y + 0.25f, z }, { 0.5f, 0.5f, 0.5f });
    e.model = GetRandomValue(0, kGiftCols * kGiftRows - 1);
    return e;
}

// Pile de cadeaux pres du depart (un nouveau cadeau y reapparait a chaque livraison)
const Vec3 kPileSpawns[] = { { -10.f, 0.f, 6.f }, { -11.f, 0.f, 7.f }, { -9.f, 0.f, 7.5f } };
// Reserve fermee : il faut traverser les murs (glitch clipping)
const Vec3 kVaultSpawns[] = { { 12.f, 0.f, -7.f }, { 13.f, 0.f, -5.f }, { 11.f, 0.f, -8.5f } };

Color colorOf(Kind k)
{
    switch (k) {
    case Kind::Floor:    return { 90, 60, 40, 255 };
    case Kind::Wall:     return { 150, 120, 90, 255 };
    case Kind::Gift:     return { 40, 200, 90, 255 };
    case Kind::Chimney:  return { 170, 60, 45, 255 };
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

    // Etabli et caisses (obstacles)
    E.push_back(box(Kind::Wall, { -4.f, 0.5f, 0.f }, { 4.f, 1.f, 2.f }));      // etabli
    E.push_back(box(Kind::Wall, { 0.f, 1.5f, -6.f }, { 3.f, 3.f, 2.f }));      // pile de caisses

    // Escalier de caisses colle a l'etagere (marches de 1 m max, sans trou)
    E.push_back(box(Kind::Wall, { -0.75f, 0.5f, 4.f }, { 1.5f, 1.0f, 2.f }));
    E.push_back(box(Kind::Wall, {  0.75f, 0.9f, 4.f }, { 1.5f, 1.8f, 2.f }));
    E.push_back(box(Kind::Wall, {  2.25f, 1.3f, 4.f }, { 1.5f, 2.6f, 2.f }));
    E.push_back(box(Kind::Wall, {  4.f, 3.f, 4.f }, { 2.f, 0.4f, 6.f }));      // etagere haute (dessus a 3,2 m)

    // Cheminees (livraison)
    chimney(E, { -14.f, 1.f, -9.f }, { 1.5f, 2.f, 1.5f });          // au sol : facile
    chimney(E, { 4.f, 4.2f, 6.f }, { 1.5f, 2.f, 1.5f });            // sur l'etagere : par l'escalier
    chimney(E, { 0.f, kHeight - 1.f, 8.f }, { 2.f, 2.f, 2.f });     // au plafond : gravite inversee

    for (const Vec3& s : kPileSpawns) E.push_back(gift(s.x, s.y, s.z));
    for (const Vec3& s : kVaultSpawns) E.push_back(gift(s.x, s.y, s.z));

    w.player = Entity{};
    w.player.kind = Kind::Reindeer;   // sans importance pour le lutin
    w.player.pos = { -10.f, 0.6f, 2.f };
    w.player.size = { 0.6f, 1.2f, 0.6f };
    w.carryingGift = false;
}

void spawnGiftAtPile(World& w)
{
    const Vec3& s = kPileSpawns[GetRandomValue(0, 2)];
    // Leger decalage pour ne pas empiler deux cadeaux exactement au meme endroit
    w.entities.push_back(gift(s.x + GetRandomValue(-5, 5) / 10.f, s.y, s.z + GetRandomValue(-5, 5) / 10.f));
}

void loadLevel()
{
    giftSheet = loadSpriteSheet("assets/gifts-sideprofil.png", kGiftCols, kGiftRows);
}

void unloadLevel()
{
    unloadSpriteSheet(giftSheet);
}

void drawGift(const Camera3D& camera, int variant, Vector3 bottom, Vector3 up)
{
    int i = variant % (kGiftCols * kGiftRows);
    drawSpriteBillboard(camera, giftSheet, i % kGiftCols, i / kGiftCols, bottom, kGiftSpriteHeight, up);
}

void drawLevel(const World& w, const Camera3D& camera)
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
        if (e.kind == Kind::Gift) {
            drawGift(camera, e.model, { p.x, p.y - e.size.y / 2, p.z });
            continue;
        }
        if (e.kind == Kind::Chimney) {
            // Brique + ouverture noire du cote de la piece
            DrawCube(p, e.size.x, e.size.y, e.size.z, c);
            DrawCubeWires(p, e.size.x, e.size.y, e.size.z, { 90, 30, 20, 255 });
            float side = e.pos.y > kHeight / 2 ? -1.f : 1.f;
            DrawCube({ p.x, p.y + side * (e.size.y / 2), p.z }, e.size.x * 0.6f, 0.05f, e.size.z * 0.6f, BLACK);
            continue;
        }
        DrawCube(p, e.size.x, e.size.y, e.size.z, c);
        DrawCubeWires(p, e.size.x, e.size.y, e.size.z, ColorBrightness(c, -0.4f));
    }
}
