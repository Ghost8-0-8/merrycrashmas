#include "level/level.hpp"
#include "raylib.h"
#include "rlgl.h"
#include "utils/spritesheet.hpp"
#include <cmath>
#include <vector>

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

// --- Cheminees de livraison : rangee "Variantes" de up-piped.png (5 modeles) ---
SpriteSheet chimneySheet;
const std::vector<Rectangle> kChimneyRegions = {   // zones approximatives, resserrees au chargement
    { 26, 670, 300, 270 }, { 326, 670, 288, 270 }, { 618, 670, 292, 270 },
    { 914, 670, 288, 270 }, { 1202, 670, 298, 270 },
};

// Cheminee = corps solide (collision) + zone de livraison de meme taille (dessinee).
// variant : modele de cheminee (Entity::model de la zone)
void chimney(std::vector<Entity>& E, Vec3 pos, Vec3 size, int variant)
{
    Entity body = box(Kind::Wall, pos, size);
    body.visible = false;            // dessinee via la zone Chimney
    E.push_back(body);
    Entity zone = box(Kind::Chimney, pos, size);
    zone.model = variant;
    E.push_back(zone);
}

// --- Foyer et decoration : piped.png ---
// Le halo lumineux de cette planche est semi-transparent (alpha < 0,95), les objets non
constexpr float kDecorAlphaCut = 0.95f;
SpriteSheet decorSheet;   // atlas : une frame par element de DecorSprite
SpriteSheet fireSheet;    // 6 frames de flammes
enum DecorSprite { D_FIREPLACE, D_LOGS, D_GIFTS, D_CANDY, D_BELL, D_BOW, D_STOCKING, D_HOLLY, D_SNOW };
const std::vector<Rectangle> kDecorRegions = {   // meme ordre que DecorSprite
    { 50, 40, 280, 390 },      // foyer de face
    { 985, 765, 150, 120 },    // panier de buches
    { 1295, 720, 210, 160 },   // pile de cadeaux
    { 790, 890, 75, 115 },     // sucre d'orge
    { 905, 925, 65, 75 },      // cloche
    { 1000, 912, 130, 90 },    // noeud
    { 1195, 902, 85, 105 },    // chaussette
    { 1318, 922, 68, 66 },     // houx
    { 1405, 908, 112, 70 },    // tas de neige
};
const Rectangle kFireArea = { 40, 440, 1040, 240 };   // rangee des flammes animees
const SpriteAnim kFireAnim = { 0, 6, 10.f, true };

// Foyer contre le mur du fond (z-), avec un corps solide
constexpr float kFireplaceHeight = 2.6f;
constexpr float kFireplaceWidth = 1.7f;              // largeur du sprite a cette hauteur
constexpr float kFireplaceDepth = 0.8f;
const Vector3 kFireplaceFeet = { -7.f, 0.f, -kHalfZ + kFireplaceDepth };   // bas-centre de la face avant
// Ouverture du foyer dans le sprite, en fraction de sa hauteur (mesure sur piped.png)
constexpr float kFireBottom = 0.137f;
constexpr float kFireHeight = 0.31f;
// Particules
constexpr int kSparks = 28;
constexpr float kSparkRise = 1.3f;     // m parcourus sur une vie
constexpr int kSmokePuffs = 10;
constexpr float kSmokeRise = 3.5f;

// Orientation d'un decor : face camera, ou plaque contre un mur (direction ou il regarde)
enum Facing { FACE_CAMERA, FACE_POS_Z, FACE_NEG_Z, FACE_POS_X, FACE_NEG_X };
struct Decor { DecorSprite sprite; Vector3 feet; float height; Facing facing; };
std::vector<Decor> decors;

Vector3 rightOf(Facing f)
{
    switch (f) {
    case FACE_POS_Z: return { 1.f, 0.f, 0.f };
    case FACE_NEG_Z: return { -1.f, 0.f, 0.f };
    case FACE_POS_X: return { 0.f, 0.f, -1.f };
    case FACE_NEG_X: return { 0.f, 0.f, 1.f };
    default:         return { 1.f, 0.f, 0.f };
    }
}

void buildDecor()
{
    decors.clear();
    const float fz = kFireplaceFeet.z;
    // Autour du foyer
    decors.push_back({ D_LOGS, { kFireplaceFeet.x - 1.4f, 0.f, fz - 0.3f }, 0.45f, FACE_POS_Z });
    decors.push_back({ D_GIFTS, { kFireplaceFeet.x + 1.5f, 0.f, fz - 0.2f }, 0.75f, FACE_POS_Z });
    // Sucres d'orge geants autour de la pile de cadeaux du depart
    decors.push_back({ D_CANDY, { -12.6f, 0.f, 8.6f }, 1.1f, FACE_CAMERA });
    decors.push_back({ D_CANDY, { -7.8f, 0.f, 8.8f }, 1.1f, FACE_CAMERA });
    // Chaussettes accrochees au mur au-dessus de la pile
    for (float x : { -12.f, -10.5f, -9.f })
        decors.push_back({ D_STOCKING, { x, 1.7f, kHalfZ - 0.02f }, 0.6f, FACE_NEG_Z });
    // Neige sur la pile de caisses
    decors.push_back({ D_SNOW, { -0.8f, 3.f, -6.3f }, 0.25f, FACE_CAMERA });
    decors.push_back({ D_SNOW, { 0.9f, 3.f, -5.6f }, 0.2f, FACE_CAMERA });
    // Guirlande en haut des murs : noeud, houx, cloche
    const DecorSprite garland[] = { D_BOW, D_HOLLY, D_BELL, D_HOLLY };
    const float heights[] = { 0.6f, 0.45f, 0.5f, 0.45f };
    constexpr float y = 5.2f, wall = 0.02f;
    int k = 0;
    for (float x = -13.f; x <= 13.f; x += 2.f, ++k) {
        decors.push_back({ garland[k % 4], { x, y, -kHalfZ + wall }, heights[k % 4], FACE_POS_Z });
        decors.push_back({ garland[(k + 2) % 4], { x, y, kHalfZ - wall }, heights[(k + 2) % 4], FACE_NEG_Z });
    }
    for (float z = -8.f; z <= 8.f; z += 2.f, ++k) {
        decors.push_back({ garland[k % 4], { -kHalfX + wall, y, z }, heights[k % 4], FACE_POS_X });
        decors.push_back({ garland[(k + 2) % 4], { kHalfX - wall, y, z }, heights[(k + 2) % 4], FACE_NEG_X });
    }
}

// Pseudo-aleatoire stable (0..1) : les particules n'ont pas d'etat, tout depend du temps
float hash01(int i)
{
    unsigned h = (unsigned)i * 2654435761u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return (h & 0xFFFF) / 65535.f;
}

// Etincelles qui montent du foyer et s'eteignent
void drawSparks(Vector3 base, float t)
{
    for (int i = 0; i < kSparks; ++i) {
        float life = 0.9f + 0.7f * hash01(i * 3 + 1);
        float p = std::fmod(t / life + hash01(i), 1.f);
        Vector3 pos = {
            base.x + (hash01(i * 7 + 2) - 0.5f) * 0.6f + std::sin(t * 3.f + i) * 0.1f * p,
            base.y + p * kSparkRise * (0.6f + 0.4f * hash01(i * 5 + 3)),
            base.z + 0.1f + p * 0.3f * hash01(i * 11 + 4),
        };
        Color c = { 255, (unsigned char)(210 - 130 * p), 60, (unsigned char)(255 * (1.f - p)) };
        float sz = 0.045f * (1.f - 0.5f * p);
        DrawCube(pos, sz, sz, sz, c);
    }
}

// Fumee qui sort du conduit, grossit et s'efface
void drawSmoke(Vector3 top, float t)
{
    rlDrawRenderBatchActive();
    rlDisableDepthMask();   // transparente : ne cache rien
    for (int i = 0; i < kSmokePuffs; ++i) {
        float p = std::fmod(t / 4.f + (float)i / kSmokePuffs, 1.f);
        Vector3 pos = {
            top.x + std::sin(t * 0.7f + i * 1.7f) * 0.25f * p,
            top.y + p * kSmokeRise,
            top.z + 0.3f * p,
        };
        unsigned char a = (unsigned char)(110 * (1.f - p) * (p < 0.1f ? p * 10.f : 1.f));
        DrawSphereEx(pos, 0.15f + 0.45f * p, 6, 8, { 150, 150, 160, a });
    }
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
}

void drawFireplace(float t)
{
    Vector3 right = rightOf(FACE_POS_Z);
    const Vector3& f = kFireplaceFeet;
    drawSpriteQuad(decorSheet, D_FIREPLACE, 0, { f.x, f.y, f.z + 0.01f }, kFireplaceHeight, right);
    // Flammes animees par-dessus celles du dessin
    Vector3 fire = { f.x, f.y + kFireplaceHeight * kFireBottom, f.z + 0.03f };
    drawSpriteQuad(fireSheet, spriteAnimFrame(kFireAnim, t), 0, fire, kFireplaceHeight * kFireHeight, right);
    drawSparks({ fire.x, fire.y + 0.15f, fire.z }, t);
    drawSmoke({ f.x, f.y + kFireplaceHeight - 0.1f, -kHalfZ + kFireplaceDepth / 2 }, t);
}

void drawDecor(const Camera3D& camera)
{
    for (const Decor& d : decors) {
        if (d.facing == FACE_CAMERA) drawSpriteBillboard(camera, decorSheet, d.sprite, 0, d.feet, d.height);
        else drawSpriteQuad(decorSheet, d.sprite, 0, d.feet, d.height, rightOf(d.facing));
    }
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
    case Kind::Chimney:  return { 170, 60, 45, 255 };   // glitch textures seulement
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
    chimney(E, { -14.f, 1.f, -9.f }, { 1.5f, 2.f, 1.5f }, 0);          // au sol : facile
    chimney(E, { 4.f, 4.2f, 6.f }, { 1.5f, 2.f, 1.5f }, 3);            // sur l'etagere : par l'escalier
    chimney(E, { 0.f, kHeight - 1.f, 8.f }, { 2.f, 2.f, 2.f }, 4);     // au plafond : gravite inversee

    // Foyer decoratif (solide), dessine dans drawLevel
    Entity hearth = box(Kind::Wall, { kFireplaceFeet.x, kFireplaceHeight / 2, -kHalfZ + kFireplaceDepth / 2 },
                        { kFireplaceWidth, kFireplaceHeight, kFireplaceDepth });
    hearth.visible = false;
    E.push_back(hearth);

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
    chimneySheet = loadSpriteAtlas("assets/piped/up-piped.png", kChimneyRegions);
    decorSheet = loadSpriteAtlas("assets/piped/piped.png", kDecorRegions, kDecorAlphaCut);
    fireSheet = loadSpriteSheet("assets/piped/piped.png", 6, 1, kDecorAlphaCut, kFireArea);
    buildDecor();
}

void unloadLevel()
{
    unloadSpriteSheet(giftSheet);
    unloadSpriteSheet(chimneySheet);
    unloadSpriteSheet(decorSheet);
    unloadSpriteSheet(fireSheet);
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
            // Sprite pose sur sa base, ou la tete en bas si la cheminee pend du plafond
            bool hanging = e.pos.y + e.size.y / 2 >= kHeight - 0.01f;
            float side = hanging ? -1.f : 1.f;
            Vector3 base = { p.x, p.y - side * (e.size.y / 2), p.z };
            drawSpriteBillboard(camera, chimneySheet, e.model, 0, base, e.size.y, { 0.f, side, 0.f });
            continue;
        }
        DrawCube(p, e.size.x, e.size.y, e.size.z, c);
        DrawCubeWires(p, e.size.x, e.size.y, e.size.z, ColorBrightness(c, -0.4f));
    }

    if (!w.texturesVisible) {
        // Glitch textures : le foyer (invisible, dessine en sprite) garde ses aretes
        Vector3 hearth = { kFireplaceFeet.x, kFireplaceHeight / 2, -kHalfZ + kFireplaceDepth / 2 };
        DrawCubeWires(hearth, kFireplaceWidth, kFireplaceHeight, kFireplaceDepth, LIME);
        return;
    }
    float t = (float)GetTime();
    drawFireplace(t);
    drawDecor(camera);
}
