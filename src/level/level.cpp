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

// Cheminee = corps solide (collision) + zone de livraison de meme taille (dessinee)
void chimney(std::vector<Entity>& E, Vec3 pos, Vec3 size)
{
    Entity body = box(Kind::Wall, pos, size);
    body.visible = false;            // dessinee via la zone Chimney
    E.push_back(body);
    E.push_back(box(Kind::Chimney, pos, size));
}

Entity gift(float x, float y, float z) { return box(Kind::Gift, { x, y + 0.25f, z }, { 0.5f, 0.5f, 0.5f }); }

// Pile de cadeaux pres du depart (un nouveau cadeau y reapparait a chaque livraison)
const Vec3 kPileSpawns[] = { { -10.f, 0.f, 6.f }, { -11.f, 0.f, 7.f }, { -9.f, 0.f, 7.5f } };

// Plateforme cachee : solide mais invisible, revelee par le glitch textures
void hidden(std::vector<Entity>& E, Vec3 pos, Vec3 size)
{
    Entity e = box(Kind::Wall, pos, size);
    e.visible = false;
    E.push_back(e);
}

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

// Plan de l'atelier (vue de dessus, x vers la droite, z vers le bas) :
//
//   z=-10 +--------------------------------------------------------+
//         | C1 sol      [plateforme cachee C6]   caisses  |reserve  |
//         |             <-- marches cachees --            |  C4     |
//         |                                               +--( 2 m )|
//         |                                                 corniche|
//         |      etabli               renne -> escalier de   C5     |
//         |  depart                   rennes (glitch)                |
//         |                    escalier -> etagere C2               |
//         |  pile de cadeaux               C3 (plafond)              |
//   z=+10 +--------------------------------------------------------+
//       x=-15                                                    x=+15
//
// Cheminees : C1 et C2 sans bug, C3 gravite inversee, C4 clipping (ou gravite),
// C5 rennes dupliques, C6 textures (plateformes cachees). Il en faut 5 sur 6.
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

    // Obstacles
    E.push_back(box(Kind::Wall, { -4.f, 0.5f, 0.f }, { 4.f, 1.f, 2.f }));      // etabli
    E.push_back(box(Kind::Wall, { 0.f, 1.5f, -6.f }, { 3.f, 3.f, 2.f }));      // pile de caisses

    // C1 : au sol, sans bug
    chimney(E, { -14.f, 1.f, -9.f }, { 1.5f, 2.f, 1.5f });

    // C2 : etagere haute par l'escalier de caisses, sans bug
    E.push_back(box(Kind::Wall, { -0.75f, 0.5f, 4.f }, { 1.5f, 1.0f, 2.f }));
    E.push_back(box(Kind::Wall, {  0.75f, 0.9f, 4.f }, { 1.5f, 1.8f, 2.f }));
    E.push_back(box(Kind::Wall, {  2.25f, 1.3f, 4.f }, { 1.5f, 2.6f, 2.f }));
    E.push_back(box(Kind::Wall, {  4.f, 3.f, 4.f }, { 2.f, 0.4f, 6.f }));      // etagere (dessus a 3,2 m)
    chimney(E, { 4.f, 4.2f, 6.f }, { 1.5f, 2.f, 1.5f });

    // C3 : accrochee au plafond -> GRAVITY_OVERFLOW
    chimney(E, { 0.f, kHeight - 1.f, 8.f }, { 2.f, 2.f, 2.f });

    // C4 : reserve fermee, murs de 2 m sans porte -> COLLISION_NOT_FOUND
    // (ou marcher au plafond puis retomber dedans). Une caisse interieure permet d'en ressortir.
    E.push_back(box(Kind::Wall, { 9.5f, 1.f, -6.5f }, { 0.5f, 2.f, 7.f }));
    E.push_back(box(Kind::Wall, { 12.25f, 1.f, -3.25f }, { 5.5f, 2.f, 0.5f }));
    E.push_back(box(Kind::Wall, { 11.f, 0.5f, -4.5f }, { 1.2f, 1.f, 1.2f }));   // caisse de sortie
    chimney(E, { 13.f, 1.f, -7.5f }, { 1.5f, 2.f, 1.5f });

    // C5 : corniche a 4,2 m -> REINDEER_OVERFLOW
    // Le renne est duplique en escalier vers +x : sa 4e copie arrive au bord de la corniche (x = 12).
    E.push_back(box(Kind::Reindeer, { 4.8f, 0.5f, -1.f }, { 1.6f, 1.f, 1.2f }));
    E.push_back(box(Kind::Wall, { 13.5f, 4.f, -1.f }, { 3.f, 0.4f, 3.f }));
    chimney(E, { 14.f, 5.2f, -1.f }, { 1.5f, 2.f, 1.5f });

    // C6 : cheminee flottante sur une plateforme cachee -> TEXTURE_NOT_FOUND
    hidden(E, { -2.25f, 0.5f, -6.f }, { 1.5f, 1.0f, 2.f });
    hidden(E, { -3.75f, 0.9f, -6.f }, { 1.5f, 1.8f, 2.f });
    hidden(E, { -5.25f, 1.3f, -6.f }, { 1.5f, 2.6f, 2.f });
    hidden(E, { -8.f, 3.2f, -6.f }, { 4.f, 0.4f, 2.5f });                     // dessus a 3,4 m
    chimney(E, { -8.5f, 4.4f, -6.f }, { 1.5f, 2.f, 1.5f });

    for (const Vec3& s : kPileSpawns) E.push_back(gift(s.x, s.y, s.z));

    w.player = Entity{};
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

namespace {
// Corps invisible d'une cheminee (pas une plateforme cachee) ?
bool isChimneyBody(const World& w, const Entity& e)
{
    for (const Entity& c : w.entities)
        if (c.kind == Kind::Chimney && c.pos.x == e.pos.x && c.pos.y == e.pos.y && c.pos.z == e.pos.z) return true;
    return false;
}

void drawReindeer(Vector3 p, const Entity& e, Color c)
{
    DrawCube(p, e.size.x, e.size.y, e.size.z, c);
    DrawCubeWires(p, e.size.x, e.size.y, e.size.z, ColorBrightness(c, -0.4f));
    Vector3 head = { p.x + e.size.x / 2, p.y + e.size.y * 0.6f, p.z };
    DrawCube(head, 0.5f, 0.5f, 0.5f, c);
    DrawSphere({ head.x + 0.28f, head.y, head.z }, 0.1f, RED);                    // nez
    DrawCube({ head.x - 0.1f, head.y + 0.4f, head.z - 0.2f }, 0.06f, 0.4f, 0.06f, BEIGE);   // bois
    DrawCube({ head.x - 0.1f, head.y + 0.4f, head.z + 0.2f }, 0.06f, 0.4f, 0.06f, BEIGE);
}
}

void drawLevel(const World& w)
{
    for (const Entity& e : w.entities) {
        Vector3 p = { e.pos.x, e.pos.y, e.pos.z };
        Color c = colorOf(e.kind);
        if (!w.texturesVisible) {
            // Glitch textures : plus que des aretes... et la geometrie cachee apparait
            if (!e.visible) {
                if (e.solid && !isChimneyBody(w, e))
                    DrawCubeWires(p, e.size.x, e.size.y, e.size.z, SKYBLUE);
                continue;
            }
            DrawCubeWires(p, e.size.x, e.size.y, e.size.z, LIME);
            continue;
        }
        if (!e.visible) continue;
        if (e.kind == Kind::Chimney) {
            // Brique + ouverture du cote de la piece : noire a livrer, verte une fois livree
            Color body = e.used ? Color{ 110, 90, 80, 255 } : c;
            DrawCube(p, e.size.x, e.size.y, e.size.z, body);
            DrawCubeWires(p, e.size.x, e.size.y, e.size.z, { 90, 30, 20, 255 });
            float side = e.pos.y > kHeight / 2 ? -1.f : 1.f;
            DrawCube({ p.x, p.y + side * (e.size.y / 2), p.z }, e.size.x * 0.6f, 0.05f, e.size.z * 0.6f,
                     e.used ? GREEN : BLACK);
            continue;
        }
        if (e.kind == Kind::Reindeer) { drawReindeer(p, e, c); continue; }
        DrawCube(p, e.size.x, e.size.y, e.size.z, c);
        DrawCubeWires(p, e.size.x, e.size.y, e.size.z, ColorBrightness(c, -0.4f));
    }
}
