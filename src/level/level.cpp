#include "level/level.hpp"
#include "player/player.hpp"
#include "raylib.h"
#include "rlgl.h"
#include "utils/spritesheet.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

// Conventions des niveaux :
// - Kind::Floor = indestructible (sol, plafond, baies serveur) : jamais traversable, meme en noclip.
// - Kind::Wall  = mur normal : traversable avec COLLISION_NOT_FOUND.
// - Un trou dans le sol ou le plafond = on sort du niveau = retour au depart.
// - Entite solide et invisible = plateforme cachee, revelee par TEXTURE_NOT_FOUND.
// - Renne : vel = direction de l'escalier cree par REINDEER_OVERFLOW (+0,8 m par copie).

namespace {
constexpr float kThick = 1.f;   // epaisseur sol, plafond, murs exterieurs
// Niveau 0 : meubles qui "toussent" en fil de fer apres la premiere livraison (annonce du crash)
constexpr int kCoughModel = -4;   // distinct du foyer (-1), de l'ecran (-2) et des vitres (-3) de la finale
constexpr float kCoughPeriod = 4.f, kCoughLength = 0.12f;

// --- Eclairage du monde (shader, voir drawLevel) : lumiere de base, lumieres ponctuelles, brouillard de
// profondeur, assombrissement sous le sol. Geometrie seulement : sprites et effets additifs inchanges,
// fil de fer (TEXTURE_NOT_FOUND) jamais eclaire. Shader refuse par le pilote : rendu sans eclairage.
constexpr bool kLighting = true;
constexpr int kMaxLights = 8;                                  // taille des tableaux du shader
const Vector3 kAmbient = { 0.76f, 0.72f, 0.72f };             // lumiere de base
constexpr float kLightWrap = 0.2f;          // part d'une lumiere recue par une face qui ne la regarde pas
constexpr float kFogNear = 6.f;             // m au-dela de la cible de la camera : debut du brouillard
constexpr float kFogFar = 26.f;             // m au-dela : brouillard au maximum
constexpr float kFogMax = 0.4f;
const Vector3 kFogColor = { 0.12f, 0.07f, 0.09f };            // penombre chaude
constexpr float kDepthDark = 12.f;          // m sous le sol le plus bas pour arriver au noir (gouffres)
// Lumieres ponctuelles : couleur ajoutee (0..1 par canal), rayon d'action (m)
const Vector3 kElfLight = { 0.46f, 0.40f, 0.29f };            // le lutin eclaire la zone de jeu
constexpr float kElfRadius = 7.f, kElfLightHeight = 1.4f;    // m au-dessus de son centre
const Vector3 kHearthLight = { 0.85f, 0.42f, 0.12f };         // foyer qui scintille
constexpr float kHearthRadius = 8.f;
const Vector3 kHazardLight = { 0.62f, 0.08f, 0.05f };         // pieges : rouge qui pulse
const Vector3 kHazardFrozenLight = { 0.12f, 0.3f, 0.62f };    // fige : bleu fixe
constexpr float kHazardRadius = 4.f;
const Vector3 kTargetLight = { 0.55f, 0.22f, 0.08f };         // cheminee a livrer, cadeau en main
constexpr float kTargetRadius = 3.f;
const Vector3 kDeliveredLight = { 0.1f, 0.32f, 0.12f };       // cheminee livree
constexpr float kDeliveredRadius = 2.5f;
const Vector3 kGiftLight = { 0.42f, 0.31f, 0.1f };            // cadeaux : lueur doree au sol
constexpr float kGiftRadius = 2.4f;
const Vector3 kScreenLight = { 0.1f, 0.3f, 0.8f };            // finale : l'ecran bleu eclaire la salle
constexpr float kScreenRadius = 10.f;

// --- Etat du niveau courant ---
int current = 0;
Vec3 spawn{};
std::vector<Vec3> pile;
std::vector<std::pair<Vec3, const char*>> hints;   // indice par cheminee (position de la cheminee)
Vec3 roomMin{}, roomMax{};   // interieur de la piece (pose par shell ou setRoom)
// Taille de la piece, pour placer le foyer et la deco
float roomHX = 10.f, roomHZ = 7.f, roomH = 6.f;
float moverTime = 0.f;       // horloge des objets mobiles (s'arrete si World::frozen)

Entity box(Kind kind, Vec3 pos, Vec3 size)
{
    Entity e;
    e.kind = kind;
    e.pos = pos;
    e.size = size;
    e.solid = (kind == Kind::Floor || kind == Kind::Wall || kind == Kind::Reindeer);
    return e;
}

// Boite definie par ses bornes : plus simple pour dessiner un plan
void add(std::vector<Entity>& E, Kind kind, float x0, float x1, float y0, float y1, float z0, float z1, bool visible = true)
{
    Entity e = box(kind, { (x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2 }, { x1 - x0, y1 - y0, z1 - z0 });
    e.visible = visible;
    E.push_back(e);
}

void floorRect(std::vector<Entity>& E, float x0, float x1, float z0, float z1, bool visible = true)
{
    add(E, Kind::Floor, x0, x1, -kThick, 0.f, z0, z1, visible);
}

void ceilingRect(std::vector<Entity>& E, float h, float x0, float x1, float z0, float z1, bool visible = true)
{
    add(E, Kind::Floor, x0, x1, h, h + kThick, z0, z1, visible);
}

// Dalle indestructible (sol, plafond, grille) entre y0 et y1, percee de trous rectangulaires
struct Hole { float x0, x1, z0, z1; };
void slab(std::vector<Entity>& E, float y0, float y1, float x0, float x1, float z0, float z1, std::vector<Hole> holes)
{
    // Bandes en x delimitees par les bords des trous ; dans chaque bande, les morceaux en z hors des trous
    std::vector<float> xs = { x0, x1 };
    for (const Hole& h : holes) { xs.push_back(std::fmax(x0, h.x0)); xs.push_back(std::fmin(x1, h.x1)); }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    for (size_t i = 0; i + 1 < xs.size(); ++i) {
        float a = xs[i], b = xs[i + 1];
        std::vector<Hole> cut;
        for (const Hole& h : holes)
            if (h.x0 <= a && h.x1 >= b) cut.push_back(h);
        std::sort(cut.begin(), cut.end(), [](const Hole& p, const Hole& q) { return p.z0 < q.z0; });
        float z = z0;
        for (const Hole& h : cut) {
            if (h.z0 > z) add(E, Kind::Floor, a, b, y0, y1, z, std::fmin(h.z0, z1));
            z = std::fmax(z, h.z1);
        }
        if (z < z1) add(E, Kind::Floor, a, b, y0, y1, z, z1);
    }
}


// Murs exterieurs (normaux : en noclip on peut sortir... et tomber dans le vide)
// Limites interieures de la piece (utilisees par le glitch monde qui boucle)
void setRoom(float hx, float hz, float h)
{
    roomMin = { -hx, 0.f, -hz };
    roomMax = { hx, h, hz };
    roomHX = hx; roomHZ = hz; roomH = h;
}

void shell(std::vector<Entity>& E, float hx, float hz, float h)
{
    setRoom(hx, hz, h);
    add(E, Kind::Wall, -hx - kThick, -hx, 0, h, -hz, hz);
    add(E, Kind::Wall, hx, hx + kThick, 0, h, -hz, hz);
    add(E, Kind::Wall, -hx, hx, 0, h, -hz - kThick, -hz);
    add(E, Kind::Wall, -hx, hx, 0, h, hz, hz + kThick);
}

// --- Cheminees de livraison : rangee "Variantes" de up-piped.png (5 modeles) ---
SpriteSheet chimneySheet;
const std::vector<Rectangle> kChimneyRegions = {   // zones approximatives, resserrees au chargement
    { 26, 670, 300, 270 }, { 326, 670, 288, 270 }, { 618, 670, 292, 270 },
    { 914, 670, 288, 270 }, { 1202, 670, 298, 270 },
};
const Color kDeliveredTint = { 140, 210, 140, 255 };   // cheminee deja livree : teinte verte

// Cheminee = corps solide invisible (collision) + zone de livraison de meme taille (dessinee).
// Les modeles de sprite tournent d'une cheminee a l'autre (Entity::model de la zone).
// hint : indice affiche si le joueur bloque (tutoriel et mode histoire), voir chimneyHint().
void chimney(std::vector<Entity>& E, Vec3 pos, Vec3 size, const char* hint = nullptr)
{
    if (hint) hints.push_back({ pos, hint });
    int n = 0;
    for (const Entity& e : E) n += e.kind == Kind::Chimney;
    Entity body = box(Kind::Wall, pos, size);
    body.visible = false;
    E.push_back(body);
    Entity zone = box(Kind::Chimney, pos, size);
    zone.model = n % (int)kChimneyRegions.size();
    E.push_back(zone);
}

// --- Cadeaux : planche de 6 x 4 modeles, un modele au hasard par cadeau (dans Entity::model) ---
constexpr int kGiftCols = 6, kGiftRows = 4;
constexpr float kGiftSpriteHeight = 0.6f;   // m, un peu plus que la boite de collision (0,5 m)
SpriteSheet giftSheet;

// Renne pose au sol, son escalier part dans la direction (dx, dz)
void reindeer(std::vector<Entity>& E, float x, float z, float dx, float dz)
{
    Vec3 size = dx != 0 ? Vec3{ 1.6f, 1.f, 1.2f } : Vec3{ 1.2f, 1.f, 1.6f };
    Entity r = box(Kind::Reindeer, { x, 0.5f, z }, size);
    r.vel = { dx, 0.f, dz };
    E.push_back(r);
}

// Objet en va-et-vient : boite (bornes a t = 0) deplacee de `travel` sur une periode
void mover(std::vector<Entity>& E, Kind kind, float x0, float x1, float y0, float y1, float z0, float z1,
           Vec3 travel, float period, float phase = 0.f)
{
    add(E, kind, x0, x1, y0, y1, z0, z1);
    Entity& e = E.back();
    e.origin = e.pos;
    e.travel = travel;
    e.period = period;
    e.phase = phase;
}

Entity gift(Vec3 s)
{
    Entity e = box(Kind::Gift, { s.x, s.y + 0.25f, s.z }, { 0.5f, 0.5f, 0.5f });
    e.model = GetRandomValue(0, kGiftCols * kGiftRows - 1);
    return e;
}

void begin(World& w, Vec3 start, std::vector<Vec3> giftPile)
{
    w.entities.clear();
    spawn = start;
    pile = std::move(giftPile);
    hints.clear();
    for (const Vec3& s : pile) w.entities.push_back(gift(s));
}

// ---------------------------------------------------------------------------
// Niveau 0 : premier jour (aucun bug). Apprendre a ramasser, sauter, livrer.
// ---------------------------------------------------------------------------
void level0(World& w)
{
    auto& E = w.entities;
    const float h = 6.f;
    begin(w, { -7.f, 0.6f, 0.f }, { { -7.f, 0, 4.5f }, { -8.f, 0, 5.5f }, { -6.f, 0, 5.5f } });
    floorRect(E, -10, 10, -7, 7);
    ceilingRect(E, h, -10, 10, -7, 7);
    shell(E, 10, 7, h);

    add(E, Kind::Wall, -3.5f, -0.5f, 0, 1, -4, -2);           // etabli
    E.back().model = kCoughModel;
    chimney(E, { 8.5f, 1.f, -5.5f }, { 1.5f, 2.f, 1.5f },      // au sol
            "Un cadeau en main, approche-toi de la cheminee et appuie sur E.");

    // Escalier de caisses vers un gros bloc
    add(E, Kind::Wall, 0.75f, 2.25f, 0, 1.0f, 3, 5);
    add(E, Kind::Wall, 2.25f, 3.75f, 0, 1.8f, 3, 5);
    E.back().model = kCoughModel;
    add(E, Kind::Wall, 3.75f, 8.75f, 0, 2.6f, 2.75f, 5.25f);
    chimney(E, { 7.5f, 3.6f, 4.f }, { 1.5f, 2.f, 1.5f },       // sur le bloc
            "Monte l'escalier de caisses : maintiens Espace pour sauter plus haut.");
}

// ---------------------------------------------------------------------------
// Niveau 1 : GRAVITY_OVERFLOW. Plafond, mur infranchissable, pilier.
// ---------------------------------------------------------------------------
void level1(World& w)
{
    auto& E = w.entities;
    const float h = 8.f;
    begin(w, { -10.f, 0.6f, 0.f }, { { -10.f, 0, 5.f }, { -11.f, 0, 6.f }, { -9.f, 0, 6.5f } });
    floorRect(E, -12, 12, -8, 8);
    ceilingRect(E, h, -12, 12, -8, 8);
    shell(E, 12, 8, h);

    chimney(E, { -2.f, 7.f, -5.f }, { 2.f, 2.f, 2.f },         // C1 : accrochee au plafond
            "Cheminee au plafond : place-toi dessous et appuie sur 1, tu tombes vers le haut.");

    // Mur de 5,8 m sans porte : on passe par le plafond (2,2 m de vide au-dessus)
    add(E, Kind::Wall, 3.75f, 4.25f, 0, 5.8f, -8, 8);
    chimney(E, { 10.f, 1.f, 0.f }, { 1.5f, 2.f, 1.5f },        // C2 : derriere le mur
            "Mur trop haut : passe par le plafond (1), puis 1 de l'autre cote pour retomber.");

    // Pilier de 5 m : marcher au plafond au-dessus, couper la gravite, retomber dessus
    add(E, Kind::Wall, 6.5f, 9.5f, 0, 5.f, -7, -4);
    chimney(E, { 8.9f, 6.f, -6.4f }, { 1.2f, 2.f, 1.2f },      // C3 : sur le pilier
            "Marche au plafond jusqu'au-dessus du pilier, puis 1 pour retomber dessus.");
}

// ---------------------------------------------------------------------------
// Niveau 2 : + COLLISION_NOT_FOUND. Reserve fermee, salle suspendue, bunker au toit en bois.
// ---------------------------------------------------------------------------
void level2(World& w)
{
    auto& E = w.entities;
    const float h = 8.f;
    begin(w, { -10.f, 0.6f, 0.f }, { { -10.f, 0, 5.f }, { -11.f, 0, 6.f }, { -9.f, 0, 6.5f } });
    floorRect(E, -12, 12, -8, 8);
    ceilingRect(E, h, -12, 12, -8, 8);
    shell(E, 12, 8, h);

    // C1 : reserve fermee jusqu'au plafond, la plus proche de la pile -> noclip
    add(E, Kind::Wall, -6.25f, -5.75f, 0, h, -8, -2);
    add(E, Kind::Wall, -0.25f, 0.25f, 0, h, -8, -2);
    add(E, Kind::Wall, -6.f, 0.f, 0, h, -2.25f, -1.75f);
    chimney(E, { -3.f, 1.f, -5.5f }, { 1.5f, 2.f, 1.5f }, "Reserve sans porte : appuie sur 2, et traverse le mur en bois.");

    // C2 : salle suspendue (sol indestructible a 4 m, murs normaux jusqu'au plafond)
    // -> gravite pour monter au plafond, noclip pour entrer, gravite coupee pour atterrir
    add(E, Kind::Floor, 6.f, 12.f, 3.8f, 4.2f, -8, -3);
    add(E, Kind::Wall, 5.75f, 6.25f, 4.2f, h, -8, -3);
    add(E, Kind::Wall, 6.f, 12.f, 4.2f, h, -3.25f, -2.75f);
    chimney(E, { 9.f, 5.2f, -5.5f }, { 1.5f, 2.f, 1.5f },
            "Salle suspendue : 1 pour le plafond, 2 pour traverser son mur, 1 pour atterrir.");

    // C3 : bunker en brique (indestructible) au toit en bois, escalier de caisses jusqu'au toit
    // -> noclip sur le toit : on tombe a travers. Sortie : gravite + noclip, par le toit
    add(E, Kind::Floor, 7.f, 7.5f, 0, 3.f, 3.5f, 7.5f);
    add(E, Kind::Floor, 10.5f, 11.f, 0, 3.f, 3.5f, 7.5f);
    add(E, Kind::Floor, 7.5f, 10.5f, 0, 3.f, 3.5f, 4.f);
    add(E, Kind::Floor, 7.5f, 10.5f, 0, 3.f, 7.f, 7.5f);
    add(E, Kind::Wall, 7.f, 11.f, 3.f, 3.4f, 3.5f, 7.5f);
    add(E, Kind::Wall, 4.f, 5.f, 0, 1.f, 4.75f, 6.25f);
    add(E, Kind::Wall, 5.f, 6.f, 0, 1.8f, 4.75f, 6.25f);
    add(E, Kind::Wall, 6.f, 7.f, 0, 2.6f, 4.75f, 6.25f);
    chimney(E, { 9.f, 1.f, 5.5f }, { 1.2f, 2.f, 1.2f },
            "Bunker en brique : monte sur son toit en bois par les caisses, puis 2 pour passer a travers.");
}

// ---------------------------------------------------------------------------
// Niveau 3 : + REINDEER_OVERFLOW. Gouffre sans plafond au-dessus : les rennes font le pont.
// ---------------------------------------------------------------------------
void level3(World& w)
{
    auto& E = w.entities;
    const float h = 9.f;
    begin(w, { -11.f, 0.6f, 0.f }, { { -11.f, 0, 5.f }, { -12.f, 0, 6.f }, { -10.f, 0, 6.5f } });
    // Gouffre de 6 m entre x = -2 et x = 4, ni sol ni plafond
    floorRect(E, -14, -2, -8, 8);
    floorRect(E, 4, 14, -8, 8);
    ceilingRect(E, h, -14, -2, -8, 8);
    ceilingRect(E, h, 4, 14, -8, 8);
    shell(E, 14, 8, h);

    reindeer(E, -3.f, -3.f, 1, 0);    // aller : escalier vers +x au-dessus du gouffre
    reindeer(E, 5.f, 3.f, -1, 0);     // retour : escalier vers -x

    chimney(E, { 11.f, 1.f, -5.f }, { 1.5f, 2.f, 1.5f },       // C1 : de l'autre cote
            "3 : le renne se copie en pont au-dessus du vide. Un autre renne, en face, te ramene.");

    // C2 : pilier de 5 m -> escalier de rennes (dernier palier a 4,2 m, saut de 0,8 m), ou plafond
    add(E, Kind::Wall, 8.f, 11.f, 0, 5.f, 0.5f, 3.5f);
    reindeer(E, 9.5f, -7.f, 0, 1);
    chimney(E, { 10.4f, 6.f, 2.9f }, { 1.2f, 2.f, 1.2f },
            "Un escalier de rennes (3) monte presque au sommet du pilier : saute le dernier bout.");

    // C3 : reserve fermee -> traverser + noclip
    add(E, Kind::Wall, 9.75f, 10.25f, 0, h, 5.5f, 8.f);
    add(E, Kind::Wall, 10.f, 14.f, 0, h, 5.25f, 5.75f);
    chimney(E, { 12.f, 1.f, 7.f }, { 1.5f, 2.f, 1.5f }, "Reserve fermee : traverse son mur en bois (2).");
}

// ---------------------------------------------------------------------------
// Niveau 4 : + TEXTURE_NOT_FOUND. Gouffre geant, chemins invisibles au sol et au plafond.
// ---------------------------------------------------------------------------
void level4(World& w)
{
    auto& E = w.entities;
    const float h = 9.f;
    begin(w, { -11.f, 0.6f, 0.f }, { { -11.f, 0, 5.f }, { -12.f, 0, 6.f }, { -10.f, 0, 6.5f } });
    floorRect(E, -14, -6, -8, 8);
    floorRect(E, 10, 14, -8, 8);
    ceilingRect(E, h, -14, -6, -8, 8);
    ceilingRect(E, h, 10, 14, -8, 8);
    shell(E, 14, 8, h);

    // Chemin invisible au sol (dalles de 2 m) jusqu'a l'autre rive
    const float floorPath[][2] = { { -5, 0 }, { -3, 0 }, { -1, 0 }, { -1, 2 }, { -1, 4 }, { 1, 4 }, { 3, 4 },
                                   { 5, 4 }, { 5, 2 }, { 5, 0 }, { 5, -2 }, { 7, -2 }, { 9, -2 } };
    for (auto& t : floorPath) floorRect(E, t[0] - 1, t[0] + 1, t[1] - 1, t[1] + 1, false);

    // Chemin invisible au plafond jusqu'a une cheminee suspendue au-dessus du vide
    const float ceilPath[][2] = { { -5, -4 }, { -3, -4 }, { -1, -4 }, { 1, -4 }, { 1, -6 } };
    for (auto& t : ceilPath) ceilingRect(E, h, t[0] - 1, t[0] + 1, t[1] - 1, t[1] + 1, false);
    chimney(E, { 1.f, h - 1.f, -6.6f }, { 1.2f, 2.f, 1.2f },    // C2 : gravite + textures
            "4 revele les chemins invisibles : au sol, et au plafond (1 pour y monter).");

    chimney(E, { 13.f, 1.f, -4.f }, { 1.5f, 2.f, 1.5f },         // C1 : textures
            "4 : un chemin invisible traverse le gouffre. Suis les dalles en fil de fer.");

    // C3 : corniche a 4,2 m -> textures + rennes (escalier vers +z)
    reindeer(E, 11.f, -7.2f, 0, 1);
    add(E, Kind::Wall, 10.f, 14.f, 3.8f, 4.2f, 0.f, 3.f);
    chimney(E, { 12.5f, 5.2f, 1.5f }, { 1.5f, 2.f, 1.5f }, "Corniche : l'escalier de rennes (3) de l'autre rive y monte.");
}


// ---------------------------------------------------------------------------
// Niveau 5 : + ROLLBACK_DESYNC. Les cadeaux sont au fond d'une cave sans sortie,
// suspendue dans le vide : on y saute, on prend un cadeau, on revient en arriere.
// Pas de plafond au-dessus du vide (la gravite inversee y fait sortir du niveau).
// ---------------------------------------------------------------------------
void level5(World& w)
{
    auto& E = w.entities;
    const float h = 9.f;
    begin(w, { -12.f, 0.6f, -2.f }, { { 0.5f, -5.f, 4.f }, { 2.f, -5.f, 5.f }, { 1.f, -5.f, 3.f } });
    floorRect(E, -14, -2, -8, 8);            // rive de depart ; vide au-dela de x = -2
    ceilingRect(E, h, -14, -8, -8, 8);
    shell(E, 14, 8, h);

    // Cave a 5 m sous le niveau du sol, murs indestructibles ; une fente au fond pour abandonner
    add(E, Kind::Floor, -1.f, 4.f, -6.f, -5.f, 2.f, 6.2f);
    add(E, Kind::Floor, -1.5f, -1.f, -6.f, 0.f, 1.5f, 7.5f);
    add(E, Kind::Floor, 4.f, 4.5f, -6.f, 0.f, 1.5f, 7.5f);
    add(E, Kind::Floor, -1.f, 4.f, -6.f, 0.f, 1.5f, 2.f);
    add(E, Kind::Floor, -1.f, 4.f, -6.f, 0.f, 7.f, 7.5f);

    chimney(E, { -12.f, 1.f, -6.f }, { 1.5f, 2.f, 1.5f },     // C1 : rive de depart
            "Les cadeaux sont dans la cave : saute dedans, prends-en un, puis 5 pour remonter.");
    chimney(E, { 1.5f, 1.2f, -1.5f }, { 1.5f, 2.f, 1.5f },    // C2 : flottante, a portee de saut depuis le bord
            "Cours, saute vers la cheminee flottante et appuie sur E en plein vol. 5 pour revenir.");
    // C3 : flottante en hauteur, en sautant du haut de l'escalier de rennes
    reindeer(E, -4.8f, -5.f, 1, 0);
    chimney(E, { 5.f, 5.5f, -5.f }, { 1.5f, 2.f, 1.5f },
            "Monte l'escalier de rennes (3), saute vers la cheminee haute et livre en plein vol.");
}

// ---------------------------------------------------------------------------
// Niveau 6 : + ARRAY_OUT_OF_BOUNDS. Le monde boucle : ouvertures face a face dans les
// murs exterieurs, gouffre qui ramene par le haut, compartiments sans entree.
// ---------------------------------------------------------------------------
void level6(World& w)
{
    auto& E = w.entities;
    const float hx = 12.f, hz = 8.f, h = 9.f;
    begin(w, { -9.f, 0.6f, 4.f }, { { -9.f, 0, 6.f }, { -10.f, 0, 7.f }, { -8.f, 0, 7.f } });
    setRoom(hx, hz, h);
    // Sol avec un gouffre (x 2..4, z -2..2) ; pas de plafond a l'est
    floorRect(E, -hx, 2, -hz, hz);
    floorRect(E, 4, hx, -hz, hz);
    floorRect(E, 2, 4, -hz, -2);
    floorRect(E, 2, 4, 2, hz);
    ceilingRect(E, h, -hx, 0, -hz, hz);
    // Murs exterieurs : ouvertures face a face a l'ouest et a l'est (z -1,5..1,5)
    add(E, Kind::Wall, -hx - kThick, -hx, 0, h, -hz, -1.5f);
    add(E, Kind::Wall, -hx - kThick, -hx, 0, h, 1.5f, hz);
    add(E, Kind::Wall, hx, hx + kThick, 0, h, -hz, -1.5f);
    add(E, Kind::Wall, hx, hx + kThick, 0, h, 1.5f, hz);
    add(E, Kind::Wall, -hx, hx, 0, h, -hz - kThick, -hz);
    add(E, Kind::Wall, -hx, hx, 0, h, hz, hz + kThick);

    // C1 : compartiment est ferme cote piece (et couvert), ouvert sur l'exterieur -> sortir a l'ouest
    add(E, Kind::Floor, 7.75f, 8.25f, 0, h, -3.25f, 3.25f);
    add(E, Kind::Floor, 8.25f, hx, 0, h, -3.25f, -2.75f);
    add(E, Kind::Floor, 8.25f, hx, 0, h, 2.75f, 3.25f);
    add(E, Kind::Floor, 7.75f, hx, h, h + kThick, -3.25f, 3.25f);
    chimney(E, { 10.f, 1.f, 0.f }, { 1.5f, 2.f, 1.5f },
            "Le compartiment est s'ouvre vers l'exterieur : 6, puis sors par l'ouverture ouest.");

    // C2 : pilier de 6 m au bord du gouffre -> tomber, revenir par le haut, se poser dessus
    add(E, Kind::Wall, 4.f, 6.f, 0, 6.f, -2.f, 2.f);
    chimney(E, { 5.3f, 7.f, 1.2f }, { 1.2f, 2.f, 1.2f },
            "Tombe dans le gouffre avec 6 : tu retombes du ciel, dirige-toi vers le pilier.");

    // C3 : compartiment sud ferme par des baies indestructibles et le plafond
    // -> noclip a travers le mur nord, on reapparait au sud
    add(E, Kind::Floor, -8.25f, -7.75f, 0, h, -hz, -5.f);
    add(E, Kind::Floor, -4.25f, -3.75f, 0, h, -hz, -5.f);
    add(E, Kind::Floor, -8.25f, -3.75f, 0, h, -5.25f, -4.75f);
    chimney(E, { -6.f, 1.f, -6.8f }, { 1.5f, 2.f, 1.5f },
            "Compartiment sud : avec 2 et 6, traverse le mur exterieur nord, tu reviens au sud.");
}

// ---------------------------------------------------------------------------
// Niveau 7 : + SCALE_NOT_FOUND. Conduits trop petits pour un lutin normal.
// La partie est (derriere la cloison) a des murs indestructibles : pas de raccourci.
// ---------------------------------------------------------------------------
void level7(World& w)
{
    auto& E = w.entities;
    const float hx = 12.f, hz = 8.f, h = 8.f;
    begin(w, { -10.f, 0.6f, -1.f }, { { -10.f, 0, -4.f }, { -11.f, 0, -3.f }, { -9.f, 0, -3.f } });
    setRoom(hx, hz, h);
    // Sol avec une trappe (x -9,75..-9, z 2,25..3) au fond de l'armoire serveur : on peut abandonner
    // l'armoire en sautant dedans (retour au depart) au lieu d'y rester bloque
    floorRect(E, -hx, hx, -hz, 2.25f);
    floorRect(E, -hx, hx, 3.f, hz);
    floorRect(E, -hx, -9.75f, 2.25f, 3.f);
    floorRect(E, -9.f, hx, 2.25f, 3.f);
    ceilingRect(E, h, -hx, hx, -hz, hz);
    // Mur ouest indestructible : sinon noclip + monde qui boucle menent droit dans la partie est
    add(E, Kind::Floor, -hx - kThick, -hx, 0, h, -hz, hz);
    add(E, Kind::Wall, -hx, 1.75f, 0, h, -hz - kThick, -hz);
    add(E, Kind::Wall, -hx, 1.75f, 0, h, hz, hz + kThick);
    add(E, Kind::Floor, hx, hx + kThick, 0, h, -hz, hz);
    add(E, Kind::Floor, 1.75f, hx, 0, h, -hz - kThick, -hz);
    add(E, Kind::Floor, 1.75f, hx, 0, h, hz, hz + kThick);

    // Cloison indestructible jusqu'au plafond, avec un conduit au ras du sol (0,5 m)
    add(E, Kind::Floor, 1.75f, 2.25f, 0, h, -hz, -1);
    add(E, Kind::Floor, 1.75f, 2.25f, 0, h, 1, hz);
    add(E, Kind::Floor, 1.75f, 2.25f, 0.5f, h, -1, 1);
    chimney(E, { 8.f, 1.f, 4.f }, { 1.5f, 2.f, 1.5f },               // C1 : derriere la cloison
            "7 : passe sous la cloison en brique par le conduit au ras du sol.");

    // C2 : armoire serveur fermee, conduit a 4,2 m sur sa face sud -> escalier de rennes puis miniature
    add(E, Kind::Floor, -10.25f, -9.75f, 0, 6, 2, 6);
    add(E, Kind::Floor, -6.25f, -5.75f, 0, 6, 2, 6);
    add(E, Kind::Floor, -10.f, -6.f, 0, 6, 5.75f, 6.25f);
    add(E, Kind::Floor, -10.f, -6.f, 0, 4.2f, 1.75f, 2.25f);        // face sud, sous le conduit
    add(E, Kind::Floor, -10.f, -8.5f, 4.2f, 4.7f, 1.75f, 2.25f);
    add(E, Kind::Floor, -7.5f, -6.f, 4.2f, 4.7f, 1.75f, 2.25f);
    add(E, Kind::Floor, -10.f, -6.f, 4.7f, 6, 1.75f, 2.25f);
    add(E, Kind::Floor, -10.25f, -5.75f, 6, 6.4f, 1.75f, 6.25f);    // toit
    reindeer(E, -8.f, -5.45f, 0, 1);
    chimney(E, { -8.f, 1.f, 4.5f }, { 1.2f, 2.f, 1.2f },
            "Armoire : rennes (3) jusqu'au conduit, 7 pour entrer, 5 pour ressortir.");

    // C3 : coin ferme par des baies qui s'arretent a 7,5 m -> miniature et gravite inversee
    add(E, Kind::Floor, 6.f, hx, 0, 7.5f, -3.25f, -2.75f);
    add(E, Kind::Floor, 5.75f, 6.25f, 0, 7.5f, -hz, -3.f);
    chimney(E, { 10.f, 1.f, -6.f }, { 1.5f, 2.f, 1.5f },
            "Coin ferme presque jusqu'au plafond : 7 puis 1, passe dans la fente du haut.");
}

// ---------------------------------------------------------------------------
// Niveau 8 : + THREAD_DEADLOCK. Presses, ile balayee par un laser, ascenseur.
// ---------------------------------------------------------------------------
void level8(World& w)
{
    auto& E = w.entities;
    const float h = 9.f;
    begin(w, { -12.f, 0.6f, 0.f }, { { -12.f, 0, 3.f }, { -13.f, 0, 4.f }, { -11.f, 0, 4.f } });
    floorRect(E, -14, 4, -8, 8);           // vide de x = 4 a x = 10, ile a l'est
    floorRect(E, 10, 14, -8, 8);
    ceilingRect(E, h, -14, 14, -8, 8);
    shell(E, 14, 8, h);

    // C1 : couloir de presses (colonnes jusqu'au plafond, trop rapides pour passer sans figer)
    add(E, Kind::Floor, -11.f, 3.f, 0, h, -4.25f, -3.75f);
    add(E, Kind::Floor, -11.f, 3.f, 0, h, -7.25f, -6.75f);
    add(E, Kind::Floor, 2.75f, 3.25f, 0, h, -6.75f, -4.25f);
    mover(E, Kind::Hazard, -8.f, -5.5f, 0.f, h, -6.75f, -4.25f, { 0, 1.6f, 0 }, 1.f, 0.f);
    mover(E, Kind::Hazard, -4.f, -1.5f, 0.f, h, -6.75f, -4.25f, { 0, 1.6f, 0 }, 1.f, 0.5f);
    chimney(E, { 1.f, 1.f, -5.5f }, { 1.2f, 2.f, 1.2f },
            "Presses trop rapides : 8 quand une presse est en haut, passe, recommence.");

    // C2 : plateforme mobile vers l'ile, balayee par un laser du sol au plafond
    mover(E, Kind::Floor, 4.f, 6.f, -0.5f, 0.f, -1.f, 1.f, { 4.f, 0, 0 }, 4.f);
    mover(E, Kind::Hazard, 10.f, 14.f, 0.f, h, -8.f, -7.7f, { 0, 0, 15.7f }, 3.f);
    chimney(E, { 12.5f, 1.f, 0.f }, { 1.5f, 2.f, 1.5f },
            "Prends la plateforme, puis 8 quand le laser est loin de la cheminee.");

    // C3 : corniche a 6 m, desservie par un ascenseur rapide
    add(E, Kind::Floor, -14.f, -9.f, 0, 6.f, 6.f, 8.f);
    mover(E, Kind::Floor, -9.f, -7.f, -0.5f, 0.f, 6.f, 8.f, { 0, 6.f, 0 }, 3.f);
    chimney(E, { -11.5f, 7.f, 7.f }, { 1.2f, 2.f, 1.2f },
            "Ascenseur trop rapide : monte dessus et 8 quand il est en haut.");
}

// ===========================================================================
// Mode histoire : les niveaux 0 a 8 sont le tutoriel (un bug de plus a chaque niveau).
// Ensuite, chambres de test avec les 8 bugs : chaque cheminee en demande plusieurs a la fois.
// ===========================================================================

// ---------------------------------------------------------------------------
// Histoire 1 : Recette. Gravite, clipping, rennes et textures, deux par deux.
// Gouffre au milieu, deux ponts de rennes (aller, retour).
// ---------------------------------------------------------------------------
void story1(World& w)
{
    auto& E = w.entities;
    const float hx = 13.f, hz = 8.f, h = 9.f;
    begin(w, { -10.f, 0.6f, 0.f }, { { -7.f, 0, 1.5f }, { -7.5f, 0, 2.5f }, { -6.5f, 0, 2.5f } });
    // Rive ouest (la reserve nord-ouest n'a pas de sol), gouffre de x = -4 a 4, rive est
    slab(E, -kThick, 0.f, -hx, -4.f, -hz, hz, { { -hx, -8.5f, 3.5f, hz } });
    floorRect(E, 4.f, hx, -hz, hz);
    // Plafond : rien au-dessus du gouffre, trou au-dessus du bloc de C2
    ceilingRect(E, h, -hx, -4.f, -hz, hz);
    slab(E, h, h + kThick, 4.f, hx, -hz, hz, { { 4.f, 10.f, 2.f, hz } });
    shell(E, hx, hz, h);
    reindeer(E, -4.8f, 0.f, 1, 0);    // pont aller
    reindeer(E, 4.8f, -5.5f, -1, 0);  // pont retour

    // C1 : salle suspendue sous le plafond, murs jusqu'au plafond -> gravite puis clipping
    add(E, Kind::Floor, 7.f, 11.f, 4.5f, 5.f, -7.f, -3.f);
    add(E, Kind::Wall, 7.f, 7.5f, 5.f, h, -7.f, -3.f);
    add(E, Kind::Wall, 10.5f, 11.f, 5.f, h, -7.f, -3.f);
    add(E, Kind::Wall, 7.5f, 10.5f, 5.f, h, -7.f, -6.5f);
    add(E, Kind::Wall, 7.5f, 10.5f, 5.f, h, -3.5f, -3.f);
    chimney(E, { 9.5f, 6.f, -5.f }, { 1.5f, 2.f, 1.5f },
            "La salle suspendue n'a pas de porte : inverse la gravite, puis traverse son mur.");

    // C2 : bloc de 5,4 m sous un trou du plafond -> escalier de rennes, puis une marche invisible
    reindeer(E, 12.f, -1.f, 0, 1);
    add(E, Kind::Floor, 8.6f, 9.6f, 4.5f, 4.8f, 5.f, 6.5f, false);
    add(E, Kind::Floor, 4.f, 6.5f, 0.f, 5.4f, 5.f, hz);
    chimney(E, { 5.f, 6.4f, 6.8f }, { 1.2f, 2.f, 1.2f },
            "Un escalier de rennes monte vers le bloc, mais il manque une marche... invisible.");

    // C3 : reserve fermee sans sol, chemin invisible jusqu'a la cheminee -> clipping et textures
    add(E, Kind::Wall, -hx, -8.f, 0.f, h, 3.f, 3.5f);
    add(E, Kind::Wall, -8.5f, -8.f, 0.f, h, 3.5f, hz);
    floorRect(E, -11.6f, -8.5f, 4.2f, 5.2f, false);
    floorRect(E, -12.6f, -10.6f, 5.2f, 7.6f, false);
    chimney(E, { -12.f, 1.f, 6.9f }, { 1.2f, 2.f, 1.2f },
            "La reserve n'a pas de sol : traverse son mur et marche sur un chemin invisible.");
}

// ---------------------------------------------------------------------------
// Histoire 2 : Regression. Monde qui boucle et retour en arriere, avec les autres.
// Murs exterieurs indestructibles.
// ---------------------------------------------------------------------------
void story2(World& w)
{
    auto& E = w.entities;
    const float hx = 12.f, hz = 8.f, h = 9.f;
    begin(w, { -10.f, 0.6f, 2.f }, { { -10.f, 0, 5.f }, { -11.f, 0, 5.5f }, { -9.f, 0, 5.5f } });
    setRoom(hx, hz, h);
    // Sol perce : puits (C2), fente de la chambre forte (C1), fente du compartiment (C3)
    slab(E, -kThick, 0.f, -hx, hx, -hz, hz,
         { { -4.f, -2.f, 3.f, 5.f }, { 2.5f, 3.5f, -6.5f, -5.5f }, { 9.2f, 10.f, -6.5f, -5.7f } });
    slab(E, h, h + kThick, -hx, hx, -hz, hz, { { 2.f, 6.f, -7.f, -3.f } });   // trou au-dessus de la chambre forte
    add(E, Kind::Floor, -hx - kThick, -hx, 0.f, h, -hz, hz);
    add(E, Kind::Floor, hx, hx + kThick, 0.f, h, -hz, hz);
    add(E, Kind::Floor, -hx, hx, 0.f, h, -hz - kThick, -hz);
    // Mur nord : ouverture a 4 m (x 8..10) qui donne sur le vide
    add(E, Kind::Floor, -hx, 8.f, 0.f, h, hz, hz + kThick);
    add(E, Kind::Floor, 10.f, hx, 0.f, h, hz, hz + kThick);
    add(E, Kind::Floor, 8.f, 10.f, 0.f, 4.f, hz, hz + kThick);
    add(E, Kind::Floor, 8.f, 10.f, 6.5f, h, hz, hz + kThick);

    // C1 : chambre forte au sol, toit a 3,5 m, trou du plafond au-dessus
    // -> gravite inversee + monde qui boucle : on sort par le haut, on revient par le sol, dedans
    add(E, Kind::Floor, 2.f, 2.5f, 0.f, 3.5f, -7.f, -3.f);
    add(E, Kind::Floor, 5.5f, 6.f, 0.f, 3.5f, -7.f, -3.f);
    add(E, Kind::Floor, 2.5f, 5.5f, 0.f, 3.5f, -7.f, -6.5f);
    add(E, Kind::Floor, 2.5f, 5.5f, 0.f, 3.5f, -3.5f, -3.f);
    add(E, Kind::Floor, 2.f, 6.f, 3.f, 3.5f, -7.f, -3.f);
    chimney(E, { 4.9f, 1.f, -4.1f }, { 1.f, 2.f, 1.f },
            "Chambre forte sous un trou du plafond : tombe vers le haut, le monde boucle et te ramene dedans.");

    // C2 : puits de 2,5 m sous une grille percee de 50 cm -> miniature, puis retour en arriere
    // (ou la bonde du fond et le monde qui boucle)
    slab(E, -0.3f, 0.f, -4.f, -2.f, 3.f, 5.f, { { -3.25f, -2.75f, 3.75f, 4.25f } });
    add(E, Kind::Floor, -4.5f, -4.f, -3.f, 0.f, 2.5f, 5.5f);
    add(E, Kind::Floor, -2.f, -1.5f, -3.f, 0.f, 2.5f, 5.5f);
    add(E, Kind::Floor, -4.f, -2.f, -3.f, 0.f, 2.5f, 3.f);
    add(E, Kind::Floor, -4.f, -2.f, -3.f, 0.f, 5.f, 5.5f);
    slab(E, -3.f, -2.5f, -4.f, -2.f, 3.f, 5.f, { { -4.f, -3.6f, 4.6f, 5.f } });
    chimney(E, { -2.4f, -1.7f, 3.4f }, { 0.8f, 1.6f, 0.8f },
            "La grille du puits est trop etroite pour toi... rapetisse. Pour ressortir, rembobine.");

    // C3 : compartiment ferme contre le mur sud -> escalier de rennes jusqu'a l'ouverture nord,
    // le monde boucle et on retombe dedans ; on ressort par le retour en arriere ou par la bonde
    reindeer(E, 9.f, 0.8f, 0, 1);
    add(E, Kind::Floor, 7.5f, 8.f, 0.f, 7.f, -hz, -5.f);
    add(E, Kind::Floor, 10.f, 10.5f, 0.f, 7.f, -hz, -5.f);
    add(E, Kind::Floor, 7.5f, 10.5f, 0.f, 7.f, -5.5f, -5.f);
    add(E, Kind::Floor, 7.5f, 10.5f, 6.5f, 7.f, -hz, -5.f);
    chimney(E, { 8.6f, 1.f, -6.2f }, { 1.f, 2.f, 1.f },
            "Les rennes menent a l'ouverture nord : saute dans le vide, le monde boucle.");
}

// ---------------------------------------------------------------------------
// Histoire 3 : Montee en charge. Miniature, interblocage et gravite.
// ---------------------------------------------------------------------------
void story3(World& w)
{
    auto& E = w.entities;
    const float hx = 13.f, hz = 8.f, h = 9.f;
    begin(w, { -11.f, 0.6f, 0.f }, { { -11.f, 0, 3.f }, { -12.f, 0, 3.5f }, { -10.f, 0, 3.5f } });
    setRoom(hx, hz, h);
    slab(E, -kThick, 0.f, -hx, hx, -hz, hz, { { -3.5f, 1.5f, -hz, -3.5f } });   // salle noire sans sol (C3)
    ceilingRect(E, h, -hx, hx, -hz, hz);
    add(E, Kind::Floor, -hx - kThick, -hx, 0.f, h, -hz, hz);
    add(E, Kind::Floor, hx, hx + kThick, 0.f, h, -hz, hz);
    add(E, Kind::Floor, -hx, hx, 0.f, h, -hz - kThick, -hz);
    add(E, Kind::Floor, -hx, hx, 0.f, h, hz, hz + kThick);

    // C1 : salle des machines, conduit de 50 cm au ras du sol derriere un broyeur trop rapide
    // -> figer le broyeur en haut, miniature
    add(E, Kind::Floor, -4.f, -1.5f, 0.f, h, 3.f, 3.5f);
    add(E, Kind::Floor, -0.5f, 2.f, 0.f, h, 3.f, 3.5f);
    add(E, Kind::Floor, -1.5f, -0.5f, 0.5f, h, 3.f, 3.5f);
    add(E, Kind::Floor, -4.f, -3.5f, 0.f, h, 3.5f, hz);
    add(E, Kind::Floor, 1.5f, 2.f, 0.f, h, 3.5f, hz);
    mover(E, Kind::Hazard, -1.8f, -0.2f, 0.f, 2.5f, 1.f, 3.f, { 0, 2.5f, 0 }, 0.5f);
    chimney(E, { 0.5f, 1.f, 6.5f }, { 1.5f, 2.f, 1.5f },
            "Le broyeur va trop vite : fige-le quand il est en haut, et rapetisse pour le conduit.");

    // C2 : salle suspendue sous le plafond, cheminee au plafond, deux lasers balaient le haut
    // de la halle est -> figer, gravite inversee, clipping
    add(E, Kind::Floor, 8.5f, 12.5f, 4.5f, 5.f, -7.5f, -3.5f);
    add(E, Kind::Wall, 8.5f, 9.f, 5.f, h, -7.5f, -3.5f);
    add(E, Kind::Wall, 12.f, 12.5f, 5.f, h, -7.5f, -3.5f);
    add(E, Kind::Wall, 9.f, 12.f, 5.f, h, -7.5f, -7.f);
    add(E, Kind::Wall, 9.f, 12.f, 5.f, h, -4.f, -3.5f);
    chimney(E, { 11.f, 8.f, -5.5f }, { 1.2f, 2.f, 1.2f },
            "Fige les lasers, inverse la gravite, puis traverse le mur de la salle suspendue.");
    mover(E, Kind::Hazard, 4.f, hx, 6.f, h, -hz, -7.7f, { 0, 0, 15.7f }, 2.5f, 0.f);
    mover(E, Kind::Hazard, 4.f, hx, 6.f, h, -hz, -7.7f, { 0, 0, 15.7f }, 2.5f, 0.5f);

    // C3 : salle noire fermee, conduit de 50 cm sous le plafond, sol invisible sous la cheminee
    // -> gravite inversee + miniature pour entrer, textures pour viser la dalle
    add(E, Kind::Floor, -4.f, -1.5f, 0.f, h, -3.5f, -3.f);
    add(E, Kind::Floor, -0.5f, 2.f, 0.f, h, -3.5f, -3.f);
    add(E, Kind::Floor, -1.5f, -0.5f, 0.f, h - 0.5f, -3.5f, -3.f);
    add(E, Kind::Floor, -4.f, -3.5f, 0.f, h, -hz, -3.5f);
    add(E, Kind::Floor, 1.5f, 2.f, 0.f, h, -hz, -3.5f);
    floorRect(E, -0.5f, 1.5f, -hz, -5.5f, false);
    chimney(E, { 0.9f, 1.f, -7.3f }, { 1.f, 2.f, 1.f },
            "Le conduit est en haut du mur : gravite inversee et miniature. Le sol est invisible.");
}

// ---------------------------------------------------------------------------
// Histoire 4 : Mise en production. Trois bugs par cheminee, les huit y passent.
// ---------------------------------------------------------------------------
void story4(World& w)
{
    auto& E = w.entities;
    const float hx = 14.f, hz = 9.f, h = 10.f;
    begin(w, { -6.f, 0.6f, 4.f }, { { -6.f, 0, 7.f }, { -7.f, 0, 7.5f }, { -5.f, 0, 7.5f } });
    setRoom(hx, hz, h);
    // Gouffre sud-est sans plafond (C3), trappe au fond du grenier (C2)
    slab(E, -kThick, 0.f, -hx, hx, -hz, hz, { { 2.f, hx, -hz, -3.f }, { 1.f, 1.5f, 8.5f, hz } });
    slab(E, h, h + kThick, -hx, hx, -hz, hz, { { 2.f, hx, -hz, -3.f } });
    // Murs ouest et est traversables (C1), nord et sud indestructibles
    add(E, Kind::Wall, -hx - kThick, -hx, 0.f, h, -hz, hz);
    add(E, Kind::Wall, hx, hx + kThick, 0.f, h, -hz, hz);
    add(E, Kind::Floor, -hx, hx, 0.f, h, -hz - kThick, -hz);
    add(E, Kind::Floor, -hx, hx, 0.f, h, hz, hz + kThick);

    // C1 : pare-feu contre le mur ouest, ferme cote piece, deux presses trop rapides dedans
    // -> clipping a travers le mur est + monde qui boucle, puis figer deux fois
    add(E, Kind::Floor, -8.5f, -8.f, 0.f, h, -2.5f, 2.5f);
    add(E, Kind::Floor, -hx, -8.5f, 0.f, h, 2.f, 2.5f);
    add(E, Kind::Floor, -hx, -8.5f, 0.f, h, -2.5f, -2.f);
    mover(E, Kind::Hazard, -12.8f, -12.2f, 0.f, h, -2.f, 2.f, { 0, 1.6f, 0 }, 1.f, 0.f);
    mover(E, Kind::Hazard, -11.2f, -10.6f, 0.f, h, -2.f, 2.f, { 0, 1.6f, 0 }, 1.f, 0.5f);
    chimney(E, { -8.9f, 1.f, 0.f }, { 0.8f, 2.f, 0.8f },
            "Le pare-feu s'ouvre par derriere : traverse le mur est, le monde boucle. Fige les presses.");

    // C2 : grenier ferme, conduit de 50 cm a 4,2 m -> escalier de rennes, miniature,
    // retour en arriere pour ressortir (ou la trappe du fond)
    add(E, Kind::Floor, -3.f, -0.75f, 0.f, 7.5f, 4.f, 4.5f);
    add(E, Kind::Floor, -0.25f, 2.f, 0.f, 7.5f, 4.f, 4.5f);
    add(E, Kind::Floor, -0.75f, -0.25f, 0.f, 4.2f, 4.f, 4.5f);
    add(E, Kind::Floor, -0.75f, -0.25f, 4.7f, 7.5f, 4.f, 4.5f);
    add(E, Kind::Floor, -3.f, -2.5f, 0.f, 7.5f, 4.5f, hz);
    add(E, Kind::Floor, 1.5f, 2.f, 0.f, 7.5f, 4.5f, hz);
    add(E, Kind::Floor, -3.f, 2.f, 7.f, 7.5f, 4.f, hz);
    reindeer(E, -0.5f, -3.2f, 0, 1);
    chimney(E, { -0.5f, 1.f, 6.2f }, { 1.f, 2.f, 1.f },
            "Rennes jusqu'au conduit du grenier, miniature pour entrer, rembobine pour ressortir.");

    // C3 : ile invisible au-dessus du gouffre, cheminee accrochee dessous
    // -> gravite inversee, le monde boucle (on remonte par le bas), textures pour trouver l'ile
    add(E, Kind::Floor, 7.5f, 11.5f, 8.f, 9.f, -7.5f, -3.5f, false);
    chimney(E, { 10.f, 7.f, -6.f }, { 1.f, 2.f, 1.f },
            "L'ile est invisible, au-dessus du gouffre : gravite inversee, le monde boucle, tu l'atteins par dessous.");
}

// ---------------------------------------------------------------------------
// Finale : Ecran bleu. Salle du serveur central, ecran bleu geant sur le mur est (face au depart).
// Trois cheminees a deux bugs ; une fois livrees, la phase 2 commence (game.cpp) : faire planter
// le serveur, la surchauffe devient la victoire.
// ---------------------------------------------------------------------------
constexpr int kScreenModel = -2;   // Entity::model : ecran bleu (image tournee vers -x), voir drawScreen
constexpr int kGlassModel = -3;    // Entity::model : vitre (mur transparent, dessine en dernier)

void finale(World& w)
{
    auto& E = w.entities;
    const float hx = 14.f, hz = 9.f, h = 10.f;
    begin(w, { -11.f, 0.6f, 0.f }, { { -11.f, 0, 3.f }, { -12.f, 0, 3.5f }, { -10.f, 0, 3.5f } });
    setRoom(hx, hz, h);
    floorRect(E, -hx, hx, -hz, hz);
    ceilingRect(E, h, -hx, hx, -hz, hz);
    // Murs exterieurs indestructibles, conduits de 50 cm face a face au ras du sol (x -6,75..-6,25) au nord et au sud
    add(E, Kind::Floor, -hx - kThick, -hx, 0.f, h, -hz, hz);
    add(E, Kind::Floor, hx, hx + kThick, 0.f, h, -hz, hz);
    for (float z0 : { -hz - kThick, hz }) {
        add(E, Kind::Floor, -hx, -6.75f, 0.f, h, z0, z0 + kThick);
        add(E, Kind::Floor, -6.25f, hx, 0.f, h, z0, z0 + kThick);
        add(E, Kind::Floor, -6.75f, -6.25f, 0.5f, h, z0, z0 + kThick);
    }
    add(E, Kind::Floor, hx - 0.3f, hx, 0.8f, 8.8f, -6.5f, 6.5f);   // l'ecran bleu
    E.back().model = kScreenModel;

    // C1 : coeur du serveur, estrade de 2,5 m dans une cage de verre qui monte jusqu'au plafond
    // -> gravite inversee pour passer par le plafond, clipping pour entrer dans la cage, puis retomber
    add(E, Kind::Floor, -2.f, 2.f, 0.f, 2.5f, -2.f, 2.f);
    add(E, Kind::Wall, -2.f, -1.7f, 2.5f, h, -2.f, 2.f);
    add(E, Kind::Wall, 1.7f, 2.f, 2.5f, h, -2.f, 2.f);
    add(E, Kind::Wall, -1.7f, 1.7f, 2.5f, h, -2.f, -1.7f);
    add(E, Kind::Wall, -1.7f, 1.7f, 2.5f, h, 1.7f, 2.f);
    for (size_t i = E.size() - 4; i < E.size(); ++i) E[i].model = kGlassModel;
    chimney(E, { 0.8f, 3.5f, 0.f }, { 1.f, 2.f, 1.f },
            "Le coeur est enferme jusqu'au plafond : marche au plafond, traverse la cage, retombe sur l'estrade.");

    // C2 : debordement de pile, compartiment ferme contre le mur sud, jusqu'au plafond
    // -> miniature pour le conduit du mur nord, le monde boucle et pose le lutin dedans (sortie : conduit sud)
    add(E, Kind::Floor, -8.f, -7.5f, 0.f, h, -hz, -6.f);
    add(E, Kind::Floor, -4.5f, -4.f, 0.f, h, -hz, -6.f);
    add(E, Kind::Floor, -7.5f, -4.5f, 0.f, h, -6.5f, -6.f);
    chimney(E, { -5.5f, 1.f, -7.9f }, { 1.f, 2.f, 1.f },
            "La pile deborde : rapetisse, sors par le conduit du mur nord, le monde boucle et te pose dedans.");

    // C3 : pare-feu, corniche de 4,2 m le long du mur nord, fermee jusqu'au plafond sauf une
    // ouverture de 1,4 m en haut de l'escalier de rennes, et une presse trop rapide devant la cheminee
    // -> rennes pour monter, figer la presse pour passer
    add(E, Kind::Floor, 6.f, hx, 0.f, 4.2f, 7.f, hz);
    add(E, Kind::Floor, 6.f, hx, 4.2f, h, 7.f, 7.25f);
    add(E, Kind::Floor, 6.f, 6.25f, 5.6f, h, 7.25f, hz);
    reindeer(E, -1.2f, 8.f, 1, 0);
    mover(E, Kind::Hazard, 8.5f, 10.5f, 4.2f, h, 7.25f, hz, { 0, 1.6f, 0 }, 0.8f);
    chimney(E, { 12.5f, 5.2f, 8.1f }, { 1.f, 2.f, 1.f },
            "Monte par l'escalier de rennes jusqu'a la corniche, puis fige le pare-feu quand il est en haut.");
}

// ---------------------------------------------------------------------------
// Foyer et decoration, places dans chaque niveau d'apres sa taille et son depart
// ---------------------------------------------------------------------------
// Le halo lumineux de ces planches est semi-transparent, les objets non : on le coupe
constexpr float kDecorAlphaCut = 0.95f;
constexpr float kGlowAlphaCut = 0.94f;
SpriteSheet decorSheet;   // piped.png, atlas : une frame par element de DecorSprite
SpriteSheet fireSheet;    // 6 frames de flammes
SpriteSheet treeSheet;    // grand sapin (tree.png), detoure de son fond sombre
SpriteSheet windowSheet;  // fenetre
enum DecorSprite { D_FIREPLACE, D_LOGS, D_GIFTS, D_CANDY, D_STOCKING };
const std::vector<Rectangle> kDecorRegions = {   // meme ordre que DecorSprite
    { 50, 40, 280, 390 },      // foyer de face
    { 985, 765, 150, 120 },    // panier de buches
    { 1295, 720, 210, 160 },   // pile de cadeaux
    { 790, 890, 75, 115 },     // sucre d'orge
    { 1195, 902, 85, 105 },    // chaussette
};
const Rectangle kFireArea = { 40, 440, 1040, 240 };   // rangee des flammes animees
const SpriteAnim kFireAnim = { 0, 6, 10.f, true };
// Grand sapin de face. Les petites frames animees de la planche ne sont pas utilisees : leurs
// decorations bougent d'une frame a l'autre, le sapin tremblait. Le clignotement est simule.
const std::vector<Rectangle> kTreeRegions = { { 52, 28, 380, 580 } };
constexpr float kTreeHeight = 3.2f;
constexpr float kTreeTwinkleSpeed = 2.5f;     // rad/s
constexpr float kTreeTwinkle = 0.12f;         // amplitude de la pulsation de luminosite

// --- Guirlandes : assets/decorations/decoration1-3.png, une zone approximative par guirlande ---
const char* const kGarlandPaths[] = {
    "assets/decorations/decoration1.png", "assets/decorations/decoration2.png", "assets/decorations/decoration3.png",
};
const std::vector<Rectangle> kGarlandRegions[] = {
    {   // decoration1 : sapin + boules (droites, festons)
        { 12, 56, 380, 108 }, { 412, 60, 352, 104 }, { 792, 64, 340, 100 }, { 1148, 56, 380, 112 },
        { 8, 220, 384, 140 }, { 412, 224, 348, 148 }, { 788, 216, 352, 144 }, { 1148, 216, 380, 160 },
        { 8, 548, 380, 124 }, { 408, 548, 356, 132 }, { 788, 544, 352, 132 }, { 1160, 560, 368, 124 },
    },
    {   // decoration2 : longues guirlandes enneigees
        { 24, 12, 732, 140 }, { 796, 12, 716, 136 }, { 24, 160, 728, 152 }, { 792, 168, 720, 152 },
        { 20, 308, 744, 120 }, { 20, 440, 740, 132 }, { 792, 436, 724, 164 }, { 24, 588, 736, 128 },
        { 792, 596, 724, 152 }, { 20, 740, 740, 128 }, { 792, 748, 724, 140 }, { 40, 872, 708, 144 },
    },
    {   // decoration3 : festons lumineux
        { 24, 68, 484, 128 }, { 536, 52, 464, 188 }, { 1024, 56, 488, 184 }, { 532, 264, 472, 128 },
        { 20, 432, 484, 168 }, { 1040, 436, 464, 168 }, { 536, 624, 456, 160 }, { 1024, 636, 496, 156 },
    },
};
constexpr int kGarlandSheets = 3;
SpriteSheet garlandSheets[kGarlandSheets];
constexpr float kGarlandWidth = 3.4f;       // m
constexpr float kGarlandMaxHeight = 0.85f;  // m, les festons hauts sont reduits
constexpr float kGarlandSpacing = 4.2f;     // m entre deux centres
constexpr float kGarlandTop = 0.5f;         // m sous le plafond

// --- Fenetres : sur les murs lateraux, nuit et neige derriere la vitre ---
constexpr float kWindowHeight = 2.4f;
constexpr float kWindowBottom = 1.3f;
// Carreaux dans le sprite, en fraction de sa largeur / hauteur depuis le bas (mesure sur window.png)
constexpr float kPaneX0 = 0.204f, kPaneX1 = 0.811f, kPaneY0 = 0.125f, kPaneY1 = 0.715f;
const Color kNightSky = { 16, 26, 58, 255 };
constexpr int kSnowPerWindow = 16;

// Foyer contre le mur du fond (z-), en face du depart ; corps solide = Wall avec ce modele
constexpr int kFireplaceModel = -1;
constexpr float kFireplaceHeight = 3.6f;
constexpr float kFireplaceWidth = kFireplaceHeight * 240.f / 364.f;   // proportions du sprite
constexpr float kFireplaceDepth = 1.f;
Vector3 fireplaceFeet{};                             // bas-centre de la face avant
bool hasHearth = false;                              // faux si le niveau n'a pas de place libre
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
struct Decor {
    const SpriteSheet* sheet;
    int frame;           // colonne de la frame (ligne 0)
    Vector3 feet;
    float height;
    Facing facing;
    bool twinkle = false;   // luminosite qui pulse (guirlande du sapin)
};
std::vector<Decor> decors;
struct Window { Vector3 feet; Facing facing; };
std::vector<Window> windows;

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

// Direction vers la piece d'un decor plaque au mur
Vector3 normalOf(Facing f)
{
    Vector3 r = rightOf(f);
    return { -r.z, 0.f, r.x };
}

// Largeur / hauteur (en pixels) d'une frame d'atlas, 1 si la planche n'est pas chargee
float aspect(const SpriteSheet& s, int frame)
{
    Rectangle r = spriteFrame(s, frame, 0);
    return r.height > 0 ? r.width / s.refHeights[frame] : 1.f;
}

// Frise de guirlandes le long d'un mur : centres espaces de kGarlandSpacing, en partant du milieu
void addGarlands(float length, float y, Facing facing, Vector3 wallCenter, int& k)
{
    int n = (int)((length - 1.f) / kGarlandSpacing);
    if (n < 1) n = 1;
    Vector3 r = rightOf(facing);
    for (int i = 0; i < n; ++i, ++k) {
        const SpriteSheet& sh = garlandSheets[k % kGarlandSheets];
        int count = (int)sh.frames.size();
        if (count == 0) continue;
        int frame = (k * 7 / kGarlandSheets) % count;   // ordre melange, different d'un mur a l'autre
        float height = kGarlandWidth / aspect(sh, frame);
        if (height > kGarlandMaxHeight) height = kGarlandMaxHeight;
        float off = (i - (n - 1) / 2.f) * kGarlandSpacing;
        Vector3 feet = { wallCenter.x + r.x * off, y - height, wallCenter.z + r.z * off };
        decors.push_back({ &sh, frame, feet, height, facing });
    }
}

// Coin du foyer (foyer, buches, cadeaux, sapin) : emprise au sol autour de son centre x
constexpr float kHearthLeft = kFireplaceWidth / 2 + 0.9f;    // m a gauche du centre (buches)
constexpr float kHearthRight = kFireplaceWidth / 2 + 3.f;    // m a droite (cadeaux, sapin)
constexpr float kHearthDepth = 2.2f;                         // m depuis le mur (sapin compris)
constexpr float kHearthSearchStep = 0.5f;

// Point (x, z) sur un sol au niveau 0 ?
bool onFloor(const World& w, float x, float z)
{
    for (const Entity& e : w.entities)
        if (e.kind == Kind::Floor && std::fabs(e.pos.y + e.size.y / 2) < 0.05f
            && std::fabs(x - e.pos.x) <= e.size.x / 2 && std::fabs(z - e.pos.z) <= e.size.z / 2)
            return true;
    return false;
}

// Le coin du foyer centre en x tient-il contre le mur du fond sans rien toucher, sur du sol ?
bool hearthFits(const World& w, float x, float hx, float hz)
{
    float x0 = x - kHearthLeft, x1 = x + kHearthRight;
    float z0 = -hz, z1 = -hz + kHearthDepth;
    if (x0 < -hx || x1 > hx) return false;
    for (const Entity& e : w.entities) {
        // Boite de l'entite ; le sol (dessus a 0) et le plafond sont hors de la tranche 0,05..hauteur
        float ex0 = e.pos.x - e.size.x / 2, ex1 = e.pos.x + e.size.x / 2;
        float ey0 = e.pos.y - e.size.y / 2, ey1 = e.pos.y + e.size.y / 2;
        float ez0 = e.pos.z - e.size.z / 2, ez1 = e.pos.z + e.size.z / 2;
        if (ex1 > x0 && ex0 < x1 && ez1 > z0 + 0.01f && ez0 < z1 && ey1 > 0.05f && ey0 < kTreeHeight)
            return false;
    }
    return onFloor(w, x0, z0 + 0.1f) && onFloor(w, x1, z0 + 0.1f)
        && onFloor(w, x0, z1) && onFloor(w, x1, z1) && onFloor(w, x, z1);
}

// Foyer (solide) et decoration du niveau qui vient d'etre construit
void addDecor(World& w)
{
    const float hx = roomHX, hz = roomHZ, h = roomH;
    constexpr float wall = 0.02f;   // decolle du mur : pas de scintillement
    decors.clear();
    windows.clear();

    // Foyer contre le mur du fond, au plus pres du depart sur une place libre (rien a toucher,
    // du sol dessous) ; buches, cadeaux et sapin a cote. Pas de place : pas de foyer.
    hasHearth = false;
    for (float d = 0.f; d <= 2 * hx && !hasHearth; d += kHearthSearchStep)
        for (float x : { spawn.x + d, spawn.x - d })
            if (hearthFits(w, x, hx, hz)) { fireplaceFeet = { x, 0.f, -hz + kFireplaceDepth }; hasHearth = true; break; }
    if (hasHearth) {
        const float x = fireplaceFeet.x, fz = fireplaceFeet.z, side = kFireplaceWidth / 2;
        Entity hearth = box(Kind::Wall, { x, kFireplaceHeight / 2, -hz + kFireplaceDepth / 2 },
                            { kFireplaceWidth, kFireplaceHeight, kFireplaceDepth });
        hearth.model = kFireplaceModel;
        w.entities.push_back(hearth);
        decors.push_back({ &decorSheet, D_LOGS, { x - side - 0.5f, 0.f, fz - 0.3f }, 0.55f, FACE_POS_Z });
        decors.push_back({ &decorSheet, D_GIFTS, { x + side + 0.6f, 0.f, fz - 0.2f }, 0.9f, FACE_POS_Z });
        decors.push_back({ &treeSheet, 0, { x + side + 2.2f, 0.f, -hz + 1.4f }, kTreeHeight, FACE_CAMERA, true });
    }

    // Sucres d'orge de part et d'autre de la pile de cadeaux, chaussettes au mur derriere
    if (!pile.empty()) {
        float px = 0, py = 0, pz = 0;   // sucres d'orge poses a la hauteur de la pile (cave du niveau 5)
        for (const Vec3& s : pile) { px += s.x; py += s.y; pz += s.z; }
        px /= pile.size(); py /= pile.size(); pz /= pile.size();
        decors.push_back({ &decorSheet, D_CANDY, { px - 2.2f, py, pz + 0.6f }, 1.1f, FACE_CAMERA });
        decors.push_back({ &decorSheet, D_CANDY, { px + 2.2f, py, pz + 0.6f }, 1.1f, FACE_CAMERA });
        for (float dx : { -1.5f, 0.f, 1.5f })
            decors.push_back({ &decorSheet, D_STOCKING, { px + dx, 1.7f, hz - wall }, 0.6f, FACE_NEG_Z });
    }

    // Deux fenetres sur chaque mur lateral
    for (float z : { -hz / 2, hz / 2 }) {
        windows.push_back({ { -hx + 3 * wall, kWindowBottom, z }, FACE_POS_X });
        windows.push_back({ { hx - 3 * wall, kWindowBottom, z }, FACE_NEG_X });
    }

    // Frise de guirlandes en haut des quatre murs, dans un ordre qui change a chaque niveau
    int k = current * 5;
    const float top = h - kGarlandTop;
    addGarlands(2 * hx, top, FACE_POS_Z, { 0.f, 0.f, -hz + wall }, k);
    addGarlands(2 * hz, top, FACE_NEG_X, { hx - wall, 0.f, 0.f }, k);
    addGarlands(2 * hx, top, FACE_NEG_Z, { 0.f, 0.f, hz - wall }, k);
    addGarlands(2 * hz, top, FACE_POS_X, { -hx + wall, 0.f, 0.f }, k);

    // Reperes des passages secrets : deux sucres d'orge en portique (sans collision)
    if (current == 4)   // debut du chemin invisible, au bord du gouffre
        for (float z : { -1.4f, 1.4f }) decors.push_back({ &decorSheet, D_CANDY, { -6.3f, 0.f, z }, 1.1f, FACE_CAMERA });
    if (current == 6)   // ouverture du mur ouest
        for (float z : { -1.9f, 1.9f }) decors.push_back({ &decorSheet, D_CANDY, { -11.6f, 0.f, z }, 1.1f, FACE_CAMERA });
}

const LevelInfo kLevels[] = {
    { "Premier jour au service colis",
      "ZQSD et souris pour bouger, Espace pour sauter, E pour ramasser et livrer.", 60.f, 0, 6.f },
    { "Le premier plantage",
      "Touche 1 : la gravite s'inverse, appuie encore pour retomber. Marche au plafond !", 75.f, 1, 8.f },
    { "Fuite de memoire",
      "Touche 2 : traverse le bois. La brique, le sol et le plafond restent solides.", 90.f, 2, 8.f },
    { "Rennes en double",
      "Touche 3 : chaque renne se copie en escalier. Fais-en un pont au-dessus du vide.", 110.f, 3, 9.f },
    { "Ecran noir",
      "Touche 4 : sans textures, les chemins invisibles du gouffre apparaissent.", 150.f, 4, 9.f },
    { "Desynchronisation",
      "Touche 5 : retour 3 s en arriere. Saute dans la cave, prends un cadeau, remonte !", 130.f, 5, 9.f },
    { "Hors limites",
      "Touche 6 : le monde boucle. Sors par un bord ou tombe : tu reviens de l'autre cote.", 140.f, 6, 9.f },
    { "Mise a l'echelle",
      "Touche 7 : lutin miniature. Il passe dans les conduits, mais saute moins haut.", 150.f, 7, 8.f },
    { "Interblocage",
      "Touche 8 : fige presses, lasers et ascenseurs. Choisis bien le moment.", 170.f, 8, 9.f },
    // Mode histoire : les 8 bugs, combines
    { "Recette",
      "Mode histoire : chaque cheminee demande deux bugs. Surveille la surchauffe.", 200.f, 8, 9.f },
    { "Regression",
      "Sors par le haut, reviens par le bas. Le retour en arriere est une sortie de secours.", 220.f, 8, 9.f },
    { "Montee en charge",
      "Fige, retrecis, retourne-toi. Trois bugs a la fois chauffent tres vite.", 220.f, 8, 9.f },
    { "Mise en production",
      "Dernier test avant la tournee : trois bugs par cheminee, les huit y passent.", 260.f, 8, 10.f },
    { "Ecran bleu", "Livre les trois cheminees du serveur central... puis fais-le planter.", 240.f, 8, 10.f, true },
};
void (*const kBuilders[])(World&) = { level0, level1, level2, level3, level4, level5, level6, level7, level8,
                                       story1, story2, story3, story4,
                                       finale };
}

int levelCount() { return (int)(sizeof(kLevels) / sizeof(kLevels[0])); }
int firstStoryLevel() { return 9; }
const LevelInfo& levelInfo(int index) { return kLevels[index]; }

float levelPar(int index)
{
    // Temps objectif (etoile du chrono) : 3 a 4 fois le temps du banc de test, a recaler en jouant
    static const float kPar[] = { 25.f, 30.f, 35.f, 45.f, 60.f, 50.f, 55.f, 60.f, 70.f, 80.f, 90.f, 90.f, 105.f, 90.f };
    const int n = (int)(sizeof(kPar) / sizeof(kPar[0]));
    if (index >= 0 && index < n) return kPar[index];
    // Niveau sans temps objectif : la moitie du temps imparti (hors bornes : valeur neutre, pas de lecture hors tableau)
    if (index >= 0 && index < levelCount()) return kLevels[index].time * 0.5f;
    return 60.f;
}

void buildLevel(World& w, int index)
{
    current = index;
    moverTime = 0.f;
    kBuilders[index](w);
    w.boundsMin = roomMin;
    w.boundsMax = roomMax;
    addDecor(w);
    w.player = Entity{};
    w.player.pos = spawn;
    w.player.size = { 0.6f, 1.2f, 0.6f };
    resetPlayerMotion();
    w.carryingGift = false;
    w.timeLeft = kLevels[index].time;
}

void respawnPlayer(World& w)
{
    w.player.pos = spawn;
    w.player.vel = {};
    resetPlayerMotion();
    if (w.carryingGift) {
        w.carryingGift = false;
        spawnGiftAtPile(w);
    }
}

const char* chimneyHint(const Entity& c)
{
    for (const auto& [p, text] : hints)
        if (std::fabs(p.x - c.pos.x) + std::fabs(p.y - c.pos.y) + std::fabs(p.z - c.pos.z) < 0.01f) return text;
    return nullptr;
}

bool isOutOfLevel(const World& w)
{
    const Vec3& p = w.player.pos;
    float h = kLevels[current].height;
    return p.y < -10.f || p.y > h + 10.f || std::fabs(p.x) > 40.f || std::fabs(p.z) > 40.f;
}

void spawnGiftAtPile(World& w)
{
    if (pile.empty()) return;
    const Vec3& s = pile[GetRandomValue(0, (int)pile.size() - 1)];
    // Leger decalage pour ne pas empiler deux cadeaux exactement au meme endroit
    w.entities.push_back(gift({ s.x + GetRandomValue(-5, 5) / 10.f, s.y, s.z + GetRandomValue(-5, 5) / 10.f }));
}

int chimneyCount(const World& w)
{
    int n = 0;
    for (const Entity& e : w.entities) n += e.kind == Kind::Chimney;
    return n;
}

int chimneysDelivered(const World& w)
{
    int n = 0;
    for (const Entity& e : w.entities) n += e.kind == Kind::Chimney && e.used;
    return n;
}

bool isCeilingMounted(const Entity& c)
{
    return c.pos.y + c.size.y / 2 >= kLevels[current].height - 0.01f;
}

bool isOuterShell(const World& w, const Entity& e)
{
    constexpr float eps = 0.01f;
    return e.pos.x + e.size.x / 2 <= w.boundsMin.x + eps || e.pos.x - e.size.x / 2 >= w.boundsMax.x - eps
        || e.pos.z + e.size.z / 2 <= w.boundsMin.z + eps || e.pos.z - e.size.z / 2 >= w.boundsMax.z - eps;
}

namespace {
// --- Vue en coupe : la camera recule derriere un mur exterieur, qui n'est alors pas dessine ---
bool cutFace[4] = {};               // faces interieures masquees pour cette image : x-, x+, z-, z+
constexpr float kCutDecor = 0.3f;   // m : decor plaque a moins de cette distance d'une face masquee, cache

// Aussi quand le lutin est passe de l'autre cote du mur (clipping vers le vide) : la camera, restee
// dans la piece, le voit tomber au lieu de fixer le mur
void updateCutAway(Vector3 cam, Vec3 pl)
{
    cutFace[0] = cam.x < roomMin.x || pl.x < roomMin.x - kThick;
    cutFace[1] = cam.x > roomMax.x || pl.x > roomMax.x + kThick;
    cutFace[2] = cam.z < roomMin.z || pl.z < roomMin.z - kThick;
    cutFace[3] = cam.z > roomMax.z || pl.z > roomMax.z + kThick;
}

// Mur exterieur entre la camera et la piece
bool cutAway(const World& w, const Entity& e)
{
    return isOuterShell(w, e)
        && ((cutFace[0] && e.pos.x < roomMin.x) || (cutFace[1] && e.pos.x > roomMax.x)
            || (cutFace[2] && e.pos.z < roomMin.z) || (cutFace[3] && e.pos.z > roomMax.z));
}

// Decor contre une face masquee : il flotterait dans le vide
bool nearCutFace(Vector3 p)
{
    return (cutFace[0] && p.x < roomMin.x + kCutDecor) || (cutFace[1] && p.x > roomMax.x - kCutDecor)
        || (cutFace[2] && p.z < roomMin.z + kCutDecor) || (cutFace[3] && p.z > roomMax.z - kCutDecor);
}
}

namespace {
// --- Shader d'eclairage du monde (reglages en haut du fichier) ---
// Sommets du lot rlgl deja en coordonnees monde (rlPushMatrix est applique cote CPU) : fragPos = position.
const char* kWorldVs = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec4 vertexColor;
uniform mat4 mvp;
out vec2 fragTexCoord;
out vec4 fragColor;
out vec3 fragPos;
void main()
{
    fragTexCoord = vertexTexCoord;
    fragColor = vertexColor;
    fragPos = vertexPosition;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";

// Normale de la face tiree des derivees ecran (tournee vers la camera, juste aussi sans culling) ;
// lignes (derivee nulle en travers) : eclairees de face
const char* kWorldFs = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
in vec3 fragPos;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform vec3 camPos;
uniform vec3 ambient;
uniform float wrap;
uniform int lightCount;
uniform vec4 lightPos[8];
uniform vec3 lightCol[8];
uniform vec3 fogColor;
uniform vec3 fog;
uniform vec2 ground;
out vec4 finalColor;
void main()
{
    vec4 c = texture(texture0, fragTexCoord) * colDiffuse * fragColor;
    vec3 cr = cross(dFdx(fragPos), dFdy(fragPos));
    float n2 = dot(cr, cr);
    vec3 n = n2 > 1e-14 ? cr * inversesqrt(n2) : vec3(0.0);
    vec3 light = ambient;
    for (int i = 0; i < lightCount; ++i) {
        vec3 d = lightPos[i].xyz - fragPos;
        float d2 = dot(d, d), r = lightPos[i].w;
        float k = clamp(1.0 - d2 / (r * r), 0.0, 1.0);
        float facing = n2 > 1e-14 ? wrap + (1.0 - wrap) * max(dot(n, d) * inversesqrt(max(d2, 1e-4)), 0.0) : 1.0;
        light += lightCol[i] * (k * k * facing);
    }
    vec3 rgb = c.rgb * light;
    rgb *= clamp(1.0 + (fragPos.y - ground.x) / ground.y, 0.0, 1.0);
    float f = clamp((distance(fragPos, camPos) - fog.x) / (fog.y - fog.x), 0.0, 1.0) * fog.z;
    finalColor = vec4(mix(rgb, fogColor, f), c.a);
}
)";

Shader worldShader{};
bool worldShaderOk = false;      // faux : pilote qui refuse le shader, rendu sans eclairage
bool lightingWanted = true;      // reglage "Eclairage" (setWorldLighting) : faux, rendu sans eclairage
struct WorldLocs { int camPos, ambient, wrap, lightCount, lightPos, lightCol, fogColor, fog, ground; } locs{};
bool litFrame = false;   // eclairage actif pour cette image (shader charge, reglage actif, textures visibles)
bool litOn = false;      // shader du monde en cours

// Geometrie eclairee (on) ou effet dessine tel quel (off). Les sprites (drawQuad) coupent le shader :
// jamais de sprite entre setLit(true) et setLit(false).
void setLit(bool on)
{
    on = on && litFrame;
    if (on == litOn) return;
    litOn = on;
    if (on) BeginShaderMode(worldShader);
    else EndShaderMode();
}

void loadWorldShader()
{
    worldShader = LoadShaderFromMemory(kWorldVs, kWorldFs);
    worldShaderOk = kLighting && worldShader.id != 0 && worldShader.id != rlGetShaderIdDefault();
    if (!worldShaderOk) {
        TraceLog(LOG_WARNING, "LEVEL: shader d'eclairage indisponible, rendu sans eclairage");
        return;
    }
    const Shader& s = worldShader;
    locs = { GetShaderLocation(s, "camPos"), GetShaderLocation(s, "ambient"), GetShaderLocation(s, "wrap"),
             GetShaderLocation(s, "lightCount"), GetShaderLocation(s, "lightPos"), GetShaderLocation(s, "lightCol"),
             GetShaderLocation(s, "fogColor"), GetShaderLocation(s, "fog"), GetShaderLocation(s, "ground") };
    SetShaderValue(s, locs.ambient, &kAmbient, SHADER_UNIFORM_VEC3);
    SetShaderValue(s, locs.wrap, &kLightWrap, SHADER_UNIFORM_FLOAT);
    SetShaderValue(s, locs.fogColor, &kFogColor, SHADER_UNIFORM_VEC3);
}

void unloadWorldShader()
{
    if (worldShader.id != 0) UnloadShader(worldShader);   // ne libere jamais le shader par defaut
    worldShader = {};
    worldShaderOk = false;
}

Color colorOf(Kind k)
{
    switch (k) {
    case Kind::Floor:    return { 70, 60, 75, 255 };    // indestructible : gris violace
    case Kind::Wall:     return { 150, 120, 90, 255 };
    case Kind::Gift:     return { 40, 200, 90, 255 };
    case Kind::Chimney:  return { 170, 60, 45, 255 };   // glitch textures seulement
    case Kind::Reindeer: return { 140, 90, 50, 255 };
    case Kind::Hazard:   return { 255, 60, 30, 255 };
    }
    return MAGENTA;
}

// --- Moquette : texture generee (bordeaux, grain de fibre, losanges dores), repetee sur les sols ---
constexpr int kCarpetSize = 256;           // pixels, un motif complet
constexpr float kCarpetTile = 1.5f;        // m couverts par un motif
// Une couleur de moquette par niveau du tutoriel (le mode histoire garde la premiere)
const Color kCarpetBases[] = {
    { 118, 22, 34, 255 }, { 26, 76, 46, 255 }, { 30, 44, 96, 255 }, { 88, 34, 96, 255 }, { 20, 80, 86, 255 },
    { 110, 62, 24, 255 }, { 90, 18, 50, 255 }, { 40, 70, 30, 255 }, { 60, 60, 80, 255 },
};
constexpr int kCarpets = (int)(sizeof(kCarpetBases) / sizeof(kCarpetBases[0]));
const Color kCarpetThread = { 176, 128, 52, 255 };
constexpr float kCarpetGrain = 22.f;       // amplitude du grain (niveaux de gris)
constexpr float kCarpetLift = 0.003f;      // m au-dessus du sol : pas de scintillement
Texture2D carpets[kCarpets]{};

// Bruit stable par pixel, periodique sur la taille de la texture (motif raccordable)
float carpetNoise(int x, int y)
{
    unsigned h = (unsigned)(x % kCarpetSize) * 73856093u ^ (unsigned)(y % kCarpetSize) * 19349663u;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return (h & 0xFFFF) / 65535.f;
}

Texture2D makeCarpet(Color base)
{
    Image img = GenImageColor(kCarpetSize, kCarpetSize, base);
    Color* px = (Color*)img.data;
    for (int y = 0; y < kCarpetSize; ++y)
        for (int x = 0; x < kCarpetSize; ++x) {
            // Fibres : bruit fin + un peu de bruit plus large (touffes)
            float n = carpetNoise(x, y) - 0.5f;
            float tuft = carpetNoise(x / 4 * 4, y / 4 * 4) - 0.5f;
            float k = (n * 0.6f + tuft * 0.4f) * kCarpetGrain;
            // Losange dore centre sur la case, et un point au centre
            float u = (float)x / kCarpetSize - 0.5f, v = (float)y / kCarpetSize - 0.5f;
            float diamond = std::fabs(std::fabs(u) + std::fabs(v) - 0.42f);
            float dot = std::sqrt(u * u + v * v);
            float thread = diamond < 0.012f ? 0.55f : (dot < 0.03f ? 0.45f : 0.f);
            Color b = base, t = kCarpetThread;
            auto mix = [&](unsigned char a, unsigned char c) {
                float m = a + (c - a) * thread + k;
                return (unsigned char)(m < 0 ? 0 : m > 255 ? 255 : m);
            };
            px[y * kCarpetSize + x] = { mix(b.r, t.r), mix(b.g, t.g), mix(b.b, t.b), 255 };
        }
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&tex);
    SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(tex, TEXTURE_WRAP_REPEAT);
    return tex;
}

// Un sol = dalle Floor fine dont le dessus est dans la piece (pas un plafond ni une baie serveur)
bool isWalkableFloor(const Entity& e)
{
    float top = e.pos.y + e.size.y / 2;
    return e.kind == Kind::Floor && e.size.y <= 1.f && top < roomH - 1.f;
}

// Texture sur le dessus de la dalle, coordonnees de texture en metres monde (raccord entre dalles)
void drawTopTexture(const Entity& e, unsigned int texId, float tile)
{
    float x0 = e.pos.x - e.size.x / 2, x1 = e.pos.x + e.size.x / 2;
    float z0 = e.pos.z - e.size.z / 2, z1 = e.pos.z + e.size.z / 2;
    float y = e.pos.y + e.size.y / 2 + kCarpetLift;
    rlSetTexture(texId);
    rlBegin(RL_QUADS);
    rlColor4ub(255, 255, 255, 255);
    rlNormal3f(0.f, 1.f, 0.f);
    rlTexCoord2f(x0 / tile, z0 / tile); rlVertex3f(x0, y, z0);
    rlTexCoord2f(x0 / tile, z1 / tile); rlVertex3f(x0, y, z1);
    rlTexCoord2f(x1 / tile, z1 / tile); rlVertex3f(x1, y, z1);
    rlTexCoord2f(x1 / tile, z0 / tile); rlVertex3f(x1, y, z0);
    rlEnd();
    rlSetTexture(0);
}

void drawCarpet(const Entity& e) { drawTopTexture(e, carpets[current < kCarpets ? current : 0].id, kCarpetTile); }

// --- TEXTURE_NOT_FOUND : damier magenta / noir de texture manquante sur les sols visibles ---
constexpr float kMissingTile = 1.f;        // m couverts par un motif (2 x 2 cases de 50 cm)
const Color kMissingMagenta = { 150, 0, 150, 255 };
Texture2D missingTex{};

Texture2D makeMissingTexture()
{
    Image img = GenImageChecked(256, 256, 128, 128, kMissingMagenta, BLACK);
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&tex);
    SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(tex, TEXTURE_WRAP_REPEAT);
    return tex;
}

void drawMissingFloor(const Entity& e) { drawTopTexture(e, missingTex.id, kMissingTile); }

// Aretes par type en fil de fer (au lieu du meme vert partout)
Color wireColorOf(Kind k)
{
    switch (k) {
    case Kind::Floor:    return { 190, 120, 255, 255 };
    case Kind::Gift:     return GOLD;
    case Kind::Chimney:  return { 255, 70, 50, 255 };
    case Kind::Hazard:   return RED;
    case Kind::Reindeer: return ORANGE;
    case Kind::Wall:     return LIME;
    }
    return LIME;
}

// Plateforme cachee revelee : aretes bleues, remplissage additif qui pulse, lignes tous les 50 cm
// sur les faces du dessus et du dessous (chemins au sol et au plafond)
constexpr float kRevealGrid = 0.5f;
void drawRevealedPlatform(const Entity& e, float t)
{
    Vector3 p = { e.pos.x, e.pos.y, e.pos.z };
    float x0 = e.pos.x - e.size.x / 2, x1 = e.pos.x + e.size.x / 2;
    float z0 = e.pos.z - e.size.z / 2, z1 = e.pos.z + e.size.z / 2;
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    DrawCube(p, e.size.x, e.size.y, e.size.z, ColorAlpha(SKYBLUE, 0.10f + 0.06f * std::sin(t * 4.f)));
    Color line = ColorAlpha(SKYBLUE, 0.45f);
    for (float y : { e.pos.y - e.size.y / 2 - 0.005f, e.pos.y + e.size.y / 2 + 0.005f }) {
        for (float x = x0 + kRevealGrid; x < x1 - 0.01f; x += kRevealGrid) DrawLine3D({ x, y, z0 }, { x, y, z1 }, line);
        for (float z = z0 + kRevealGrid; z < z1 - 0.01f; z += kRevealGrid) DrawLine3D({ x0, y, z }, { x1, y, z }, line);
    }
    EndBlendMode();
    rlEnableDepthMask();
    DrawCubeWires(p, e.size.x, e.size.y, e.size.z, SKYBLUE);
}

// --- Bois : lambris de planches horizontales, texture generee, sur toutes les faces des murs ---
constexpr int kWoodSize = 256;             // pixels, un motif complet
constexpr float kWoodTile = 2.f;           // m couverts par un motif
constexpr int kWoodPlanks = 8;             // planches par motif (25 cm chacune)
const Color kWoodBase = { 150, 98, 58, 255 };
constexpr float kWoodPlankShade = 18.f;    // variation de teinte d'une planche a l'autre
constexpr float kWoodGrain = 16.f;         // amplitude du veinage
Texture2D wood{};

Texture2D makeWood()
{
    constexpr float kTau = 6.2831853f;
    const int plankH = kWoodSize / kWoodPlanks;
    Image img = GenImageColor(kWoodSize, kWoodSize, kWoodBase);
    Color* px = (Color*)img.data;
    for (int y = 0; y < kWoodSize; ++y) {
        int plank = y / plankH, inPlank = y % plankH;
        float shade = (carpetNoise(plank * 17, 3) - 0.5f) * 2.f * kWoodPlankShade;
        int joint = (int)(carpetNoise(plank * 29, 7) * kWoodSize);   // raccord de planche, decale
        float phase = carpetNoise(plank * 41, 11) * kTau;
        for (int x = 0; x < kWoodSize; ++x) {
            float u = (float)x / kWoodSize;
            // Veinage : ondulations periodiques (raccord du motif) le long de la planche
            float wave = std::sin(kTau * (3.f * u) + phase + inPlank * 0.35f);
            float grain = std::sin(kTau * (2.f * u) + inPlank * 0.9f + 2.f * wave);
            float k = shade + grain * kWoodGrain * 0.6f + (carpetNoise(x, y) - 0.5f) * 10.f;
            if (inPlank == 0 || inPlank == plankH - 1) k -= 45.f;    // joint entre planches
            else if (inPlank == 1) k += 12.f;                         // arete eclairee
            if (x == joint || x == (joint + 1) % kWoodSize) k -= 40.f;
            auto c = [&](unsigned char a) { float m = a + k; return (unsigned char)(m < 0 ? 0 : m > 255 ? 255 : m); };
            px[y * kWoodSize + x] = { c(kWoodBase.r), c(kWoodBase.g), c(kWoodBase.b), 255 };
        }
    }
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&tex);
    SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(tex, TEXTURE_WRAP_REPEAT);
    return tex;
}

// Boite habillee de bois. Coordonnees de texture en metres monde : les planches restent
// horizontales et alignees d'un mur a l'autre. Les faces sont ombrees selon leur orientation
// (lumiere qui vient d'en haut) pour garder du relief sans eclairage. hue : teinte (noclip).
constexpr unsigned char kShadeX = 195, kShadeZ = 220, kShadeTop = 255, kShadeBottom = 140;
void drawTexturedBox(const Entity& e, const Texture2D& tex, float t, float tint = 1.f, Color hue = WHITE)
{
    float x0 = e.pos.x - e.size.x / 2, x1 = e.pos.x + e.size.x / 2;
    float y0 = e.pos.y - e.size.y / 2, y1 = e.pos.y + e.size.y / 2;
    float z0 = e.pos.z - e.size.z / 2, z1 = e.pos.z + e.size.z / 2;
    auto v = [&](float u, float w, float x, float y, float z) { rlTexCoord2f(u / t, w / t); rlVertex3f(x, y, z); };
    auto shade = [&](unsigned char s) {
        float k = s * tint;
        auto ch = [&](unsigned char c) { float m = k * c / 255.f; return (unsigned char)(m > 255.f ? 255.f : m); };
        rlColor4ub(ch(hue.r), ch(hue.g), ch(hue.b), 255);
    };

    rlDisableBackfaceCulling();
    rlSetTexture(tex.id);
    rlBegin(RL_QUADS);
    shade(kShadeX);   // faces x : motif le long de z
    v(z0, -y0, x0, y0, z0); v(z1, -y0, x0, y0, z1); v(z1, -y1, x0, y1, z1); v(z0, -y1, x0, y1, z0);
    v(z0, -y0, x1, y0, z0); v(z1, -y0, x1, y0, z1); v(z1, -y1, x1, y1, z1); v(z0, -y1, x1, y1, z0);
    shade(kShadeZ);   // faces z : motif le long de x
    v(x0, -y0, x0, y0, z0); v(x1, -y0, x1, y0, z0); v(x1, -y1, x1, y1, z0); v(x0, -y1, x0, y1, z0);
    v(x0, -y0, x0, y0, z1); v(x1, -y0, x1, y0, z1); v(x1, -y1, x1, y1, z1); v(x0, -y1, x0, y1, z1);
    shade(kShadeTop);   // dessus
    v(x0, z0, x0, y1, z0); v(x1, z0, x1, y1, z0); v(x1, z1, x1, y1, z1); v(x0, z1, x0, y1, z1);
    shade(kShadeBottom);   // dessous
    v(x0, z0, x0, y0, z0); v(x1, z0, x1, y0, z0); v(x1, z1, x1, y0, z1); v(x0, z1, x0, y0, z1);
    rlEnd();
    rlSetTexture(0);
    rlDrawRenderBatchActive();   // dessine avant de reactiver le culling
    rlEnableBackfaceCulling();
}

void drawWoodBox(const Entity& e, float tint = 1.f) { drawTexturedBox(e, wood, kWoodTile, tint); }

// --- Brique : appareil en quinconce, texture generee, sur les blocs indestructibles (Kind::Floor) ---
constexpr int kBrickSize = 256;            // pixels, un motif complet
constexpr float kBrickTile = 2.f;          // m couverts par un motif : briques de 50 x 25 cm
constexpr int kBrickRows = 8, kBrickCols = 4;
constexpr int kMortar = 3;                 // pixels de joint
const Color kBrickBase = { 156, 66, 48, 255 };
const Color kMortarColor = { 150, 140, 128, 255 };
constexpr float kBrickShade = 26.f;        // variation de teinte d'une brique a l'autre
const Color kBrickEdge = { 70, 34, 26, 255 };
Texture2D brick{};

Texture2D makeBrick()
{
    const int rowH = kBrickSize / kBrickRows, brickW = kBrickSize / kBrickCols;
    Image img = GenImageColor(kBrickSize, kBrickSize, kMortarColor);
    Color* px = (Color*)img.data;
    for (int y = 0; y < kBrickSize; ++y) {
        int row = y / rowH, by = y % rowH;
        int offset = (row % 2) * brickW / 2;   // quinconce
        for (int x = 0; x < kBrickSize; ++x) {
            int bx = (x + offset) % brickW, col = ((x + offset) / brickW) % kBrickCols;
            float grain = (carpetNoise(x, y) - 0.5f) * 14.f;
            if (by < kMortar || bx < kMortar) {   // joint de mortier
                auto m = [&](unsigned char c) { float v = c + grain * 0.6f; return (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v); };
                px[y * kBrickSize + x] = { m(kMortarColor.r), m(kMortarColor.g), m(kMortarColor.b), 255 };
                continue;
            }
            float k = (carpetNoise(col * 31 + row * 7, row * 3 + 1) - 0.5f) * 2.f * kBrickShade + grain;
            if (by == kMortar || bx == kMortar) k += 16.f;                   // arete eclairee
            else if (by == rowH - 1 || bx == brickW - 1) k -= 22.f;          // arete dans l'ombre
            auto c = [&](unsigned char b) { float v = b + k; return (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v); };
            px[y * kBrickSize + x] = { c(kBrickBase.r), c(kBrickBase.g), c(kBrickBase.b), 255 };
        }
    }
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&tex);
    SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(tex, TEXTURE_WRAP_REPEAT);
    return tex;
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
    const Vector3& f = fireplaceFeet;
    if (nearCutFace({ f.x, f.y, f.z - kFireplaceDepth })) return;   // vue en coupe : mur du fond masque
    drawSpriteQuad(decorSheet, D_FIREPLACE, 0, { f.x, f.y, f.z + 0.01f }, kFireplaceHeight, right);
    // Flammes animees par-dessus celles du dessin
    Vector3 fire = { f.x, f.y + kFireplaceHeight * kFireBottom, f.z + 0.03f };
    drawSpriteQuad(fireSheet, spriteAnimFrame(kFireAnim, t), 0, fire, kFireplaceHeight * kFireHeight, right);
    drawSparks({ fire.x, fire.y + 0.15f, fire.z }, t);
    drawSmoke({ f.x, f.y + kFireplaceHeight - 0.1f, f.z - kFireplaceDepth / 2 }, t);
}

// ---------------------------------------------------------------------------
// Toit de maison de Noel : plafond lambrisse avec poutres et guirlandes lumineuses,
// charpente a deux pentes au-dessus (visible par les trous du plafond), tuiles et neige.
// Purement decoratif : aucune collision.
// ---------------------------------------------------------------------------
constexpr float kCeilingShade = 0.78f;     // lambris du plafond, un peu dans l'ombre
constexpr float kBeamSpacing = 3.f;        // m entre deux poutres
constexpr float kBeamWidth = 0.28f;
constexpr float kBeamDrop = 0.14f;         // m sous le plafond
constexpr float kBeamShade = 0.55f;
constexpr float kLightStep = 0.5f;         // m entre deux ampoules
constexpr float kLightSag = 0.3f;          // m de creux au milieu d'une guirlande
constexpr float kBulbRadius = 0.06f;
constexpr float kRoofPitch = 0.6f;         // hauteur du faitage / demi-profondeur de la piece
constexpr float kRoofOverhang = kThick + 0.6f;   // debord depuis l'interieur : murs (1 m) + 60 cm
constexpr float kRoofThickness = 0.25f;
constexpr float kRafterSpacing = 2.f;
constexpr float kShingleTile = 2.f;        // m couverts par le motif de tuiles (8 rangs)
constexpr float kSnowRidge = 0.45f;        // m de neige de chaque cote du faitage
constexpr float kSnowEave = 0.35f;         // m de neige au bord du toit
const Color kBulbColors[] = { { 255, 70, 60, 255 }, { 255, 200, 70, 255 }, { 90, 220, 110, 255 }, { 90, 150, 255, 255 } };
const Color kSnow = { 238, 244, 255, 255 };
const Color kLightWire = { 30, 60, 30, 255 };
Texture2D shingles{};

// Tuiles rouges en ecailles, rangs decales, bas arrondi (texture raccordable)
Texture2D makeShingles()
{
    constexpr int size = 256, rowH = size / 8, tileW = 32;
    Image img = GenImageColor(size, size, BLACK);
    Color* px = (Color*)img.data;
    for (int y = 0; y < size; ++y) {
        int row = y / rowH, ty = y % rowH;
        int offset = (row % 2) * tileW / 2;
        for (int x = 0; x < size; ++x) {
            int tx = (x + offset) % tileW, tile = ((x + offset) / tileW) % (size / tileW);
            float c = (tx - tileW / 2.f) / (tileW / 2.f);
            float edge = rowH - 7.f * (1.f - c * c);         // bas arrondi de la tuile
            float k = (carpetNoise(tile * 13 + row * 7, row) - 0.5f) * 30.f   // teinte par tuile
                    + (carpetNoise(x, y) - 0.5f) * 12.f                       // grain
                    - ty * 0.9f;                                              // ombre vers le bas
            if (ty >= edge || tx == 0) k -= 70.f;            // joint / recouvrement
            else if (ty < 2) k += 18.f;                      // haut eclaire
            auto ch = [&](float b) { float m = b + k; return (unsigned char)(m < 0 ? 0 : m > 255 ? 255 : m); };
            px[y * size + x] = { ch(158), ch(42), ch(38), 255 };
        }
    }
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&tex);
    SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(tex, TEXTURE_WRAP_REPEAT);
    return tex;
}

// Quad texture (rlgl), coordonnees de texture par sommet ; culling deja coupe par l'appelant
void texQuad(unsigned int texId, const Vector3 p[4], const Vector2 uv[4], Color c)
{
    rlSetTexture(texId);
    rlBegin(RL_QUADS);
    rlColor4ub(c.r, c.g, c.b, c.a);
    for (int i = 0; i < 4; ++i) { rlTexCoord2f(uv[i].x, uv[i].y); rlVertex3f(p[i].x, p[i].y, p[i].z); }
    rlEnd();
}

Color gray(float k) { unsigned char v = (unsigned char)(255 * (k > 1 ? 1 : k)); return { v, v, v, 255 }; }

// Dalle de plafond : le dessous est a la hauteur de la piece
bool isCeiling(const Entity& e)
{
    return e.kind == Kind::Floor && e.visible && e.size.y <= 1.f
        && std::fabs(e.pos.y - e.size.y / 2 - roomH) < 0.05f;
}

// --- Lueurs : texture radiale en additif, sans ecriture de profondeur ---
Texture2D glowTex{};
struct Bulb { Vector3 pos; Color lit, color; };   // lit : ampoule, color : son halo
std::vector<Bulb> bulbs;   // ampoules posees par drawCeiling, dessinees hors eclairage (drawBulbs), halos apres
constexpr float kBulbGlow = 0.6f;          // m, halo d'une ampoule
constexpr float kHearthGlow = 2.5f;        // m, halo du foyer
constexpr float kHearthPool = 3.f;         // m, rayon de la flaque de lumiere au sol devant le foyer
constexpr float kGiftGlow = 1.f;           // m, lueur doree derriere un cadeau

Texture2D makeGlow()
{
    constexpr int size = 64;
    Image img = GenImageColor(size, size, BLANK);
    Color* px = (Color*)img.data;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            float u = (x + 0.5f) / size * 2.f - 1.f, v = (y + 0.5f) / size * 2.f - 1.f;
            float k = std::fmax(0.f, 1.f - std::sqrt(u * u + v * v));
            px[y * size + x] = { 255, 255, 255, (unsigned char)(255.f * k * k) };   // chute douce
        }
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&tex);
    SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
    return tex;
}

void beginGlow()
{
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
}

void endGlow()
{
    EndBlendMode();
    rlEnableDepthMask();
}

// Lueur au sol (quad horizontal), entre beginGlow et endGlow
void glowPool(Vector3 c, float r, Color col)
{
    Vector3 q[4] = { { c.x - r, c.y, c.z - r }, { c.x + r, c.y, c.z - r }, { c.x + r, c.y, c.z + r }, { c.x - r, c.y, c.z + r } };
    Vector2 uv[4] = { { 0.f, 0.f }, { 1.f, 0.f }, { 1.f, 1.f }, { 0.f, 1.f } };
    rlDisableBackfaceCulling();
    texQuad(glowTex.id, q, uv, col);
    rlSetTexture(0);
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
}

// Lambris sous une dalle de plafond, poutres, guirlandes lumineuses entre les poutres
void drawCeiling(const Entity& e, float t)
{
    float x0 = e.pos.x - e.size.x / 2, x1 = e.pos.x + e.size.x / 2;
    float z0 = e.pos.z - e.size.z / 2, z1 = e.pos.z + e.size.z / 2;
    float y = e.pos.y - e.size.y / 2 - 0.004f;
    const float wt = kWoodTile;
    Vector3 p[4] = { { x0, y, z0 }, { x1, y, z0 }, { x1, y, z1 }, { x0, y, z1 } };
    Vector2 uv[4] = { { x0 / wt, z0 / wt }, { x1 / wt, z0 / wt }, { x1 / wt, z1 / wt }, { x0 / wt, z1 / wt } };
    texQuad(wood.id, p, uv, gray(kCeilingShade));

    // Poutres alignees sur une grille monde (continues d'une dalle a l'autre)
    std::vector<float> beams;
    for (float x = std::ceil((x0 + 0.3f) / kBeamSpacing) * kBeamSpacing; x < x1 - 0.3f; x += kBeamSpacing) {
        beams.push_back(x);
        Entity beam;
        beam.pos = { x, y - kBeamDrop / 2, (z0 + z1) / 2 };
        beam.size = { kBeamWidth, kBeamDrop, z1 - z0 };
        drawWoodBox(beam, kBeamShade);
    }
    rlDisableBackfaceCulling();   // drawWoodBox l'a reactive

    // Guirlandes en chainette entre deux poutres voisines, deux rangs par dalle
    float top = y - kBeamDrop;
    for (size_t b = 0; b + 1 < beams.size(); ++b)
        for (int r = 0; r < 2; ++r) {
            float z = z0 + (z1 - z0) * (r == 0 ? 0.3f : 0.7f);
            float xa = beams[b], xb = beams[b + 1];
            int n = (int)((xb - xa) / kLightStep + 0.5f);
            Vector3 prev = { xa, top, z };
            for (int i = 1; i <= n; ++i) {
                float s = (float)i / n;
                Vector3 q = { xa + (xb - xa) * s, top - kLightSag * 4.f * s * (1.f - s), z };
                DrawLine3D(prev, q, kLightWire);
                prev = q;
                if (i == n) break;
                int seed = (int)(xa * 7.f) * 131 + r * 17 + i;
                float tw = 0.55f + 0.45f * std::sin(t * 3.f + hash01(seed) * 6.28f);
                Color c = kBulbColors[(i + r + (int)b) % 4];
                Color lit = { (unsigned char)(c.r * tw), (unsigned char)(c.g * tw), (unsigned char)(c.b * tw), 255 };
                bulbs.push_back({ { q.x, q.y - kBulbRadius, q.z }, lit, ColorAlpha(c, 0.6f * tw) });
            }
        }
}

// Ampoules : elles brillent, l'eclairage du monde ne les assombrit pas
void drawBulbs()
{
    for (const Bulb& b : bulbs) DrawSphereEx(b.pos, kBulbRadius, 5, 6, b.lit);
}

// Charpente a deux pentes (faitage selon x) au-dessus de la piece, pignons, tuiles et neige
void drawRoof()
{
    const float hx = roomHX, hz = roomHZ, base = roomH + kThick;
    const float ridge = base + hz * kRoofPitch;
    const float slope = std::sqrt(hz * hz + (ridge - base) * (ridge - base));   // longueur d'une pente
    const float wt = kWoodTile, st = kShingleTile;
    const unsigned int white = rlGetTextureIdDefault();

    for (float side : { -1.f, 1.f }) {
        // Dessous en bois (vu de la piece par les trous du plafond)
        Vector3 in[4] = { { -hx, base, side * hz }, { hx, base, side * hz }, { hx, ridge, 0.f }, { -hx, ridge, 0.f } };
        Vector2 inUv[4] = { { -hx / wt, slope / wt }, { hx / wt, slope / wt }, { hx / wt, 0.f }, { -hx / wt, 0.f } };
        texQuad(wood.id, in, inUv, gray(0.62f));
        // Chevrons sombres sous la pente
        for (float x = std::ceil(-hx / kRafterSpacing) * kRafterSpacing; x <= hx; x += kRafterSpacing) {
            float a = x - 0.1f, b = x + 0.1f, d = 0.06f;
            Vector3 r[4] = { { a, base - d, side * hz }, { b, base - d, side * hz }, { b, ridge - d, 0.f }, { a, ridge - d, 0.f } };
            Vector2 ruv[4] = { { a / wt, slope / wt }, { b / wt, slope / wt }, { b / wt, 0.f }, { a / wt, 0.f } };
            texQuad(wood.id, r, ruv, gray(0.4f));
        }
        // Dessus en tuiles, avec debord
        float ez = side * (hz + kRoofOverhang), ey = base - kRoofOverhang * kRoofPitch + kRoofThickness;
        float rx = hx + kRoofOverhang, len = slope + kRoofOverhang * std::sqrt(1 + kRoofPitch * kRoofPitch);
        Vector3 out[4] = { { -rx, ey, ez }, { rx, ey, ez }, { rx, ridge + kRoofThickness, 0.f }, { -rx, ridge + kRoofThickness, 0.f } };
        Vector2 outUv[4] = { { -rx / st, len / st }, { rx / st, len / st }, { rx / st, 0.f }, { -rx / st, 0.f } };
        texQuad(shingles.id, out, outUv, WHITE);
        // Neige le long du faitage et du bord, un peu au-dessus des tuiles
        auto along = [&](float f) {   // point de la pente exterieure, f = 0 au faitage, 1 au bord
            return Vector2{ ez * f, ridge + kRoofThickness + (ey - ridge - kRoofThickness) * f };
        };
        Vector2 uv0[4] = {};
        for (float f0 : { 0.f, 1.f - kSnowEave / len }) {
            float f1 = f0 == 0.f ? kSnowRidge / len : 1.f;
            Vector2 a = along(f0), b = along(f1);
            Vector3 snow[4] = { { -rx, a.y + 0.03f, a.x }, { rx, a.y + 0.03f, a.x }, { rx, b.y + 0.03f, b.x }, { -rx, b.y + 0.03f, b.x } };
            texQuad(white, snow, uv0, kSnow);
        }
        Vector3 lip[4] = { { -rx, ey + 0.03f, ez }, { rx, ey + 0.03f, ez }, { rx, ey - 0.14f, ez }, { -rx, ey - 0.14f, ez } };
        texQuad(white, lip, uv0, kSnow);

        // Facade sous le toit, sur la face exterieure du mur : ferme les combles
        const float ow = hz + kThick;                    // face exterieure du mur (|z|)
        const float wy = along(ow / (hz + kRoofOverhang)).y - 0.02f;   // hauteur du toit au-dessus
        Vector3 face[4] = { { -hx - kThick, roomH, side * ow }, { hx + kThick, roomH, side * ow },
                            { hx + kThick, wy, side * ow }, { -hx - kThick, wy, side * ow } };
        Vector2 faceUv[4] = { { -hx / wt, -roomH / wt }, { hx / wt, -roomH / wt }, { hx / wt, -wy / wt }, { -hx / wt, -wy / wt } };
        texQuad(wood.id, face, faceUv, gray(0.9f));
        // Sous-face du debord, en bois
        Vector3 soffit[4] = { { -rx, wy, side * ow }, { rx, wy, side * ow }, { rx, ey - 0.02f, ez }, { -rx, ey - 0.02f, ez } };
        Vector2 soffitUv[4] = { { -rx / wt, 0.f }, { rx / wt, 0.f }, { rx / wt, 1.f / wt }, { -rx / wt, 1.f / wt } };
        texQuad(wood.id, soffit, soffitUv, gray(0.55f));
        // Cote interieur (vu par les trous du plafond), juste devant la tranche de la dalle
        float iz = side * (hz - 0.005f);
        Vector3 knee[4] = { { -hx, roomH, iz }, { hx, roomH, iz }, { hx, base, iz }, { -hx, base, iz } };
        Vector2 kneeUv[4] = { { -hx / wt, -roomH / wt }, { hx / wt, -roomH / wt }, { hx / wt, -base / wt }, { -hx / wt, -base / wt } };
        texQuad(wood.id, knee, kneeUv, gray(0.9f));
    }
    // Pignons en bois aux deux bouts, sur la face exterieure des murs, jusque sous les tuiles
    {
        const float ow = hz + kThick, ridgeTop = ridge + kRoofThickness;
        const float eyOut = base - kRoofOverhang * kRoofPitch + kRoofThickness;
        const float wy = ridgeTop + (eyOut - ridgeTop) * ow / (hz + kRoofOverhang) - 0.02f;
        for (float x : { -hx - kThick, hx + kThick }) {
            Vector3 band[4] = { { x, roomH, -ow }, { x, roomH, ow }, { x, wy, ow }, { x, wy, -ow } };
            Vector2 bandUv[4] = { { -ow / wt, -roomH / wt }, { ow / wt, -roomH / wt }, { ow / wt, -wy / wt }, { -ow / wt, -wy / wt } };
            texQuad(wood.id, band, bandUv, gray(0.85f));
            Vector3 tri[4] = { { x, wy, -ow }, { x, wy, ow }, { x, ridgeTop - 0.02f, 0.f }, { x, ridgeTop - 0.02f, 0.f } };
            Vector2 triUv[4] = { { -ow / wt, -wy / wt }, { ow / wt, -wy / wt }, { 0.f, -ridgeTop / wt }, { 0.f, -ridgeTop / wt } };
            texQuad(wood.id, tri, triUv, gray(0.85f));
        }
    }
    // Poutre faitiere
    Entity beam;
    beam.pos = { 0.f, ridge - 0.15f, 0.f };
    beam.size = { 2 * hx, 0.3f, 0.3f };
    drawWoodBox(beam, kBeamShade);
}

void drawHouse(const World& w, float t)
{
    bulbs.clear();
    setLit(true);
    rlDisableBackfaceCulling();
    for (const Entity& e : w.entities)
        if (isCeiling(e)) drawCeiling(e, t);
    drawRoof();   // finit par drawWoodBox, qui reactive le culling
    rlSetTexture(0);
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
    setLit(false);
    drawBulbs();
}

void drawDecor(const Camera3D& camera, float t)
{
    for (const Decor& d : decors) {
        if (nearCutFace(d.feet)) continue;   // vue en coupe
        Color tint = WHITE;
        if (d.twinkle) {
            float k = 1.f - kTreeTwinkle * (0.5f + 0.5f * std::sin(t * kTreeTwinkleSpeed));
            tint = { (unsigned char)(255 * k), (unsigned char)(255 * k), (unsigned char)(255 * k), 255 };
        }
        if (d.facing == FACE_CAMERA) drawSpriteBillboard(camera, *d.sheet, d.frame, 0, d.feet, d.height, { 0.f, 1.f, 0.f }, tint);
        else drawSpriteQuad(*d.sheet, d.frame, 0, d.feet, d.height, rightOf(d.facing), { 0.f, 1.f, 0.f }, tint);
    }
}

// Rectangle plat (deux faces) de centre c, demi-axes r et u
void drawPanel(Vector3 c, Vector3 r, Vector3 u, Color col)
{
    Vector3 a = { c.x - r.x - u.x, c.y - r.y - u.y, c.z - r.z - u.z };
    Vector3 b = { c.x + r.x - u.x, c.y + r.y - u.y, c.z + r.z - u.z };
    Vector3 d = { c.x + r.x + u.x, c.y + r.y + u.y, c.z + r.z + u.z };
    Vector3 e = { c.x - r.x + u.x, c.y - r.y + u.y, c.z - r.z + u.z };
    DrawTriangle3D(a, b, d, col); DrawTriangle3D(a, d, b, col);
    DrawTriangle3D(a, d, e, col); DrawTriangle3D(a, e, d, col);
}

// Fenetres : ciel de nuit et neige qui tombe derriere les carreaux, puis le cadre
void drawWindows(float t)
{
    float width = kWindowHeight * aspect(windowSheet, 0);
    for (size_t wi = 0; wi < windows.size(); ++wi) {
        const Window& win = windows[wi];
        if (nearCutFace(win.feet)) continue;   // vue en coupe
        Vector3 r = rightOf(win.facing), n = normalOf(win.facing);
        float x0 = (kPaneX0 - 0.5f) * width, x1 = (kPaneX1 - 0.5f) * width;
        float y0 = kPaneY0 * kWindowHeight, y1 = kPaneY1 * kWindowHeight;
        auto at = [&](float x, float y, float depth) {
            return Vector3{ win.feet.x + r.x * x + n.x * depth, win.feet.y + y, win.feet.z + r.z * x + n.z * depth };
        };
        float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
        drawPanel(at(cx, cy, -0.03f), { r.x * (x1 - x0) / 2, 0, r.z * (x1 - x0) / 2 }, { 0, (y1 - y0) / 2, 0 }, kNightSky);
        for (int i = 0; i < kSnowPerWindow; ++i) {
            int seed = (int)wi * 101 + i;
            float p = std::fmod(t * (0.12f + 0.08f * hash01(seed * 3)) + hash01(seed), 1.f);
            float x = x0 + (x1 - x0) * std::fmod(hash01(seed * 5 + 1) + 0.03f * std::sin(t * 1.5f + i), 1.f);
            float y = y1 - (y1 - y0) * p;
            float sz = 0.03f + 0.025f * hash01(seed * 7 + 2);
            DrawSphereEx(at(x, y, -0.02f), sz / 2, 4, 6, { 235, 240, 255, 230 });   // flocon rond
        }
        drawSpriteQuad(windowSheet, 0, 0, win.feet, kWindowHeight, r);
    }
}

// --- Finale : ecran bleu geant (texture generee au chargement) et vitres de la cage du coeur ---
constexpr int kScreenTexW = 1024, kScreenTexH = 640;
const Color kScreenBlue = { 0, 90, 200, 255 };
const Color kScreenFrame = { 18, 22, 40, 255 };
const Color kGlassTint = { 120, 210, 255, 45 };
const Color kGlassEdge = { 160, 230, 255, 220 };
Texture2D screenTex{};

// Facon Windows 10 : ":(", message, pourcentage, faux QR code, code d'arret (police par defaut, sans accent)
Texture2D makeScreen()
{
    Image img = GenImageColor(kScreenTexW, kScreenTexH, kScreenBlue);
    const Color pale = { 200, 222, 255, 255 };
    ImageDrawText(&img, ":(", 80, 40, 200, RAYWHITE);
    ImageDrawText(&img, "Le serveur du Pere Noel a rencontre un probleme", 80, 290, 30, RAYWHITE);
    ImageDrawText(&img, "et doit redemarrer. Fais-le planter pour de bon.", 80, 330, 30, RAYWHITE);
    ImageDrawText(&img, "Collecte des cadeaux : 99 %", 80, 390, 30, RAYWHITE);
    for (int i = 0; i < 13; ++i)   // faux QR code
        for (int j = 0; j < 13; ++j)
            if (hash01(i * 31 + j * 7 + 3) > 0.45f || (i < 3 && j < 3) || (i > 9 && j < 3) || (i < 3 && j > 9))
                ImageDrawRectangle(&img, 80 + i * 10, 460 + j * 10, 10, 10, RAYWHITE);
    ImageDrawText(&img, "Pour en savoir plus, demande au lutin de garde.", 240, 470, 22, pale);
    ImageDrawText(&img, "Code d'arret : SANTA_SERVER_EXCEPTION", 240, 520, 22, pale);
    ImageDrawText(&img, "Ce qui a echoue : naughty_list.sys", 240, 552, 22, pale);
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&tex);
    SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
    return tex;
}

// Cadre sombre, image sur la face tournee vers -x (mur est), qui gresille un peu ;
// unstable (tout est livre, phase 2) : l'image pulse lentement, le serveur vacille
void drawScreen(const Entity& e, float t, bool unstable)
{
    DrawCube({ e.pos.x, e.pos.y, e.pos.z }, e.size.x, e.size.y, e.size.z, kScreenFrame);
    const float m = 0.15f, x = e.pos.x - e.size.x / 2 - 0.01f;
    const float y0 = e.pos.y - e.size.y / 2 + m, y1 = e.pos.y + e.size.y / 2 - m;
    const float z0 = e.pos.z - e.size.z / 2 + m, z1 = e.pos.z + e.size.z / 2 - m;
    // Vu depuis la piece (on regarde vers +x), la droite de l'image est vers +z
    const Vector3 q[4] = { { x, y0, z0 }, { x, y0, z1 }, { x, y1, z1 }, { x, y1, z0 } };
    const Vector2 uv[4] = { { 0.f, 1.f }, { 1.f, 1.f }, { 1.f, 0.f }, { 0.f, 0.f } };
    // Normal : leger gresillement ; phase 2 : pulsation lente (1,5 Hz) vers le violet, pas un flash
    float b = unstable ? 0.6f + 0.4f * (0.5f + 0.5f * std::sin(t * 2.f * PI * 1.5f)) : 0.91f + 0.09f * hash01((int)(t * 12.f));
    unsigned char k = (unsigned char)(255 * b);
    rlDisableBackfaceCulling();
    texQuad(screenTex.id, q, uv, { unstable ? (unsigned char)255 : k, k, k, 255 });
    rlSetTexture(0);
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
}

// Vitres transparentes, sans ecrire la profondeur (ce qui est derriere reste visible)
void drawGlass(const std::vector<const Entity*>& glass)
{
    if (glass.empty()) return;
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    for (const Entity* g : glass) DrawCube({ g->pos.x, g->pos.y, g->pos.z }, g->size.x, g->size.y, g->size.z, kGlassTint);
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
    for (const Entity* g : glass) DrawCubeWires({ g->pos.x, g->pos.y, g->pos.z }, g->size.x, g->size.y, g->size.z, kGlassEdge);
}

// Corps invisible d'une cheminee (pas une plateforme cachee) ?
bool isChimneyBody(const World& w, const Entity& e)
{
    for (const Entity& c : w.entities)
        if (c.kind == Kind::Chimney && c.pos.x == e.pos.x && c.pos.y == e.pos.y && c.pos.z == e.pos.z) return true;
    return false;
}

// --- Renne de Noel en 3D (formes raylib, style jouet) ---
// Tout tient dans la boite de collision : dos (couverture) pile sur le dessus de la boite pour
// qu'on marche dessus, tete dans l'emprise (les copies d'escalier s'emboitent sans se traverser),
// seuls les bois depassent vers le haut. Tete tournee dans la direction de l'escalier (vel).
const Color kDeerBody = { 150, 96, 58, 255 };
const Color kDeerDark = { 98, 60, 36, 255 };       // pattes, dos
const Color kDeerLight = { 214, 182, 140, 255 };   // ventre, museau
const Color kDeerHoof = { 40, 30, 26, 255 };
const Color kDeerAntler = { 226, 200, 150, 255 };
const Color kDeerBlanket = { 190, 30, 40, 255 };
const Color kDeerGold = { 240, 190, 60, 255 };
constexpr float kDeerBob = 0.03f;                  // m de hochement de tete

void drawReindeer(Vector3 p, const Entity& e, Color)
{
    float dx = e.vel.x, dz = e.vel.z;
    if (dx == 0 && dz == 0) dx = 1;
    float len = std::sqrt(dx * dx + dz * dz);
    dx /= len; dz /= len;
    // Longueur selon la direction, largeur en travers, hauteur
    const float L = std::fabs(dx) * e.size.x + std::fabs(dz) * e.size.z;
    const float W = std::fabs(dz) * e.size.x + std::fabs(dx) * e.size.z;
    const float H = e.size.y;
    const float hl = L / 2, hw = W / 2;
    // Petit decalage d'animation propre a chaque renne
    const float t = (float)GetTime() + hash01((int)(e.pos.x * 13.f + e.pos.z * 7.f + e.pos.y * 3.f)) * 6.28f;
    const float bob = std::sin(t * 2.2f) * kDeerBob;

    rlPushMatrix();
    rlTranslatef(p.x, p.y - H / 2, p.z);
    rlRotatef(std::atan2(-dz, dx) * RAD2DEG, 0.f, 1.f, 0.f);   // +x local = avant
    // Echelle verticale : le modele est concu pour 1 m de haut
    rlScalef(1.f, H, 1.f);

    // Pattes et sabots
    const float legX = hl * 0.62f, legZ = hw * 0.42f, legTop = 0.48f;
    for (float sx : { -1.f, 1.f })
        for (float sz : { -1.f, 1.f }) {
            Vector3 top = { sx * legX, legTop, sz * legZ }, bottom = { sx * legX, 0.08f, sz * legZ };
            DrawCylinderEx(bottom, top, 0.07f, 0.09f, 8, kDeerDark);
            DrawCylinderEx({ bottom.x, 0.f, bottom.z }, bottom, 0.085f, 0.075f, 8, kDeerHoof);
        }

    // Corps : capsule horizontale, dessus a 1 m ; ventre plus clair dessous
    const float bodyR = hw * 0.62f, bodyY = 1.f - bodyR;
    DrawCapsule({ -hl * 0.55f, bodyY, 0.f }, { hl * 0.45f, bodyY, 0.f }, bodyR, 12, 6, kDeerBody);
    DrawCapsule({ -hl * 0.4f, bodyY - bodyR * 0.35f, 0.f }, { hl * 0.3f, bodyY - bodyR * 0.35f, 0.f },
                bodyR * 0.72f, 10, 4, kDeerLight);
    // Couverture rouge sur le dos (la ou on marche), liseres dores
    DrawCube({ -hl * 0.05f, 1.f - 0.02f, 0.f }, hl * 0.9f, 0.04f, W * 0.78f, kDeerBlanket);
    DrawCube({ -hl * 0.05f, 1.f - 0.015f, hw * 0.39f }, hl * 0.9f, 0.05f, 0.05f, kDeerGold);
    DrawCube({ -hl * 0.05f, 1.f - 0.015f, -hw * 0.39f }, hl * 0.9f, 0.05f, 0.05f, kDeerGold);
    // Queue blanche
    DrawSphereEx({ -hl * 0.55f - bodyR * 0.9f, bodyY + 0.1f + std::sin(t * 6.f) * 0.02f, 0.f }, 0.09f, 6, 8, RAYWHITE);

    // Cou, collier et grelot
    Vector3 neckBase = { hl * 0.45f, bodyY + 0.05f, 0.f };
    Vector3 headPos = { hl * 0.72f, 1.22f + bob, 0.f };
    DrawCapsule(neckBase, { headPos.x - 0.05f, headPos.y - 0.08f, 0.f }, 0.13f, 10, 4, kDeerBody);
    Vector3 collar = { (neckBase.x + headPos.x) / 2 - 0.02f, (neckBase.y + headPos.y) / 2 - 0.05f, 0.f };
    DrawCylinderEx({ collar.x - 0.03f, collar.y - 0.03f, 0.f }, { collar.x + 0.03f, collar.y + 0.03f, 0.f },
                   0.16f, 0.16f, 12, kDeerBlanket);
    DrawSphereEx({ collar.x + 0.1f, collar.y - 0.12f, 0.f }, 0.06f, 6, 8, kDeerGold);

    // Tete : crane + museau clair, nez rouge, yeux, oreilles
    DrawSphereEx(headPos, 0.16f, 10, 12, kDeerBody);
    Vector3 snout = { std::min(headPos.x + 0.14f, hl - 0.08f), headPos.y - 0.05f, 0.f };
    DrawCapsule(headPos, snout, 0.1f, 8, 4, kDeerLight);
    DrawSphereEx({ snout.x + 0.07f, snout.y + 0.01f, 0.f }, 0.06f, 8, 8, RED);
    for (float sz : { -1.f, 1.f }) {
        DrawSphereEx({ headPos.x + 0.08f, headPos.y + 0.06f, sz * 0.11f }, 0.03f, 6, 6, BLACK);
        DrawCapsule({ headPos.x - 0.04f, headPos.y + 0.08f, sz * 0.12f },
                    { headPos.x - 0.1f, headPos.y + 0.12f, sz * 0.24f }, 0.035f, 6, 3, kDeerDark);
    }
    // Bois : une perche par cote qui monte vers l'arriere, avec deux andouillers
    for (float sz : { -1.f, 1.f }) {
        Vector3 a = { headPos.x - 0.04f, headPos.y + 0.12f, sz * 0.07f };
        Vector3 b = { headPos.x - 0.14f, headPos.y + 0.42f, sz * 0.2f };
        Vector3 c = { headPos.x - 0.3f, headPos.y + 0.62f, sz * 0.26f };
        DrawCylinderEx(a, b, 0.03f, 0.025f, 6, kDeerAntler);
        DrawCylinderEx(b, c, 0.025f, 0.018f, 6, kDeerAntler);
        DrawCylinderEx(b, { b.x + 0.12f, b.y + 0.16f, b.z + sz * 0.02f }, 0.02f, 0.012f, 6, kDeerAntler);
        Vector3 m = { (b.x + c.x) / 2, (b.y + c.y) / 2, (b.z + c.z) / 2 };
        DrawCylinderEx(m, { m.x + 0.02f, m.y + 0.18f, m.z + sz * 0.04f }, 0.018f, 0.01f, 6, kDeerAntler);
    }
    rlPopMatrix();
}

// COLLISION_NOT_FOUND : murs traversables en cyan fantome (meme couleur que le lutin qui gresille)
const Color kNoclipWood = { 120, 215, 255, 255 };
const Color kNoclipGlow = { 0, 70, 100, 255 };   // ajoute en additif : le bois vire au cyan
const Color kNoclipEdge = { 80, 230, 255, 255 };

// Niveau 0, apres la premiere livraison : un bref apercu du glitch textures toutes les 4 s
bool serverCoughs(const World& w, float t)
{
    return current == 0 && std::fmod(t, kCoughPeriod) < kCoughLength && chimneysDelivered(w) >= 1;
}

// Hauteur de flottement d'un cadeau (chacun a son rythme)
float giftBob(const Entity& e, float t)
{
    return 0.1f + 0.08f * std::sin(t * 2.6f + e.pos.x * 1.7f + e.pos.z * 0.9f);
}

// Ombres au sol : disque sous chaque cadeau (plus petit quand il flotte), ovale sous les rennes
// poses au sol. Transparentes : n'ecrivent pas la profondeur.
void drawGroundShadows(const World& w, float t)
{
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    for (const Entity& e : w.entities) {
        float bottom = e.pos.y - e.size.y / 2;
        if (e.kind == Kind::Gift) {
            float bob = giftBob(e, t);
            float r = 0.34f * (1.f - 1.5f * bob);
            DrawCylinder({ e.pos.x, bottom + 0.01f, e.pos.z }, r, r, 0.004f, 16,
                         { 0, 0, 0, (unsigned char)(120.f * (1.f - 2.f * bob)) });
        } else if (e.kind == Kind::Reindeer && std::fabs(bottom) < 0.02f) {
            // Copies de l'escalier (en l'air) : pas d'ombre
            rlPushMatrix();
            rlTranslatef(e.pos.x, bottom + 0.012f, e.pos.z);
            rlScalef(e.size.x, 1.f, e.size.z);
            DrawCylinder({ 0.f, 0.f, 0.f }, 0.55f, 0.55f, 0.004f, 24, { 0, 0, 0, 90 });
            rlPopMatrix();
        }
    }
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
}

// Halos des ampoules du plafond, du foyer (et sa flaque de lumiere au sol), lueur doree des cadeaux
void drawGlows(const World& w, const Camera3D& camera, float t)
{
    if (glowTex.id == 0) return;
    beginGlow();
    for (const Bulb& b : bulbs) DrawBillboard(camera, glowTex, b.pos, kBulbGlow, b.color);
    for (const Entity& e : w.entities) {
        if (e.kind != Kind::Gift || !e.visible) continue;
        // Au centre du sprite, un peu en arriere : le cadeau cache le coeur de la lueur
        Vector3 c = { e.pos.x, e.pos.y - e.size.y / 2 + giftBob(e, t) + kGiftSpriteHeight / 2, e.pos.z };
        Vector3 d = { c.x - camera.position.x, c.y - camera.position.y, c.z - camera.position.z };
        float n = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (n > 0.f) { c.x += d.x / n * 0.15f; c.y += d.y / n * 0.15f; c.z += d.z / n * 0.15f; }
        DrawBillboard(camera, glowTex, c, kGiftGlow, { 255, 200, 80, 120 });
    }
    if (hasHearth) {
        const Vector3& f = fireplaceFeet;
        float flicker = 0.85f + 0.1f * std::sin(t * 7.f) + 0.05f * std::sin(t * 17.f + 1.f);
        Vector3 fire = { f.x, f.y + kFireplaceHeight * (kFireBottom + kFireHeight * 0.4f), f.z + 0.15f };
        DrawBillboard(camera, glowTex, fire, kHearthGlow * flicker, { 255, 140, 50, (unsigned char)(150 * flicker) });
        glowPool({ f.x, 0.008f, f.z + kHearthPool * 0.6f }, kHearthPool, { 255, 150, 60, (unsigned char)(56 * flicker) });
    }
    endGlow();
}

// --- Abime sous les gouffres : puits de brique qui s'enfonce dans le noir, fond "segfault" ---
// Les dalles de sol cachent tout sauf les trous : rien a calculer par niveau.
constexpr float kVoidBottom = -10.5f;        // isOutOfLevel coupe a -10 m
constexpr float kVoidTopShade = 0.45f;       // parois : gris en haut, noir en bas
const Color kVoidGrid = { 140, 20, 40, 255 };
constexpr int kVoidBits = 60;                // donnees qui remontent du fond
constexpr float kVoidBitSize = 0.06f;
constexpr float kVoidBitTop = -1.5f;

// Quad texture avec une couleur par sommet (degrade)
void texQuadShaded(unsigned int texId, const Vector3 p[4], const Vector2 uv[4], const Color c[4])
{
    rlSetTexture(texId);
    rlBegin(RL_QUADS);
    for (int i = 0; i < 4; ++i) {
        rlColor4ub(c[i].r, c[i].g, c[i].b, c[i].a);
        rlTexCoord2f(uv[i].x, uv[i].y);
        rlVertex3f(p[i].x, p[i].y, p[i].z);
    }
    rlEnd();
}

// wire : glitch textures, la grille seule. Anime avec l'horloge des objets mobiles (fige en deadlock).
void drawVoid(const World& w, const Camera3D& camera, bool wire)
{
    // Parois depuis le niveau du sol : pas de fente entre le bas des murs et le haut du puits
    const float hx = roomHX, hz = roomHZ, top = 0.f, bot = kVoidBottom, bt = kBrickTile;
    const float clock = moverTime;
    const Vector3 cam = camera.position;
    const Vec3 pl = w.player.pos;
    if (!wire) {
        setLit(true);   // parois : assombries avec la profondeur ; la grille et les donnees brillent
        rlDisableBackfaceCulling();
        const Color hi = gray(kVoidTopShade), lo = BLACK;
        const Color cs[4] = { hi, hi, lo, lo };
        for (float s : { -1.f, 1.f }) {
            // Une paroi seulement si la camera et le lutin sont du cote de la piece : sinon (chute pres
            // d'un mur exterieur, sortie en noclip) elle cacherait le lutin
            if (s * cam.x < hx && s * pl.x < hx) {
                Vector3 px[4] = { { s * hx, top, -hz }, { s * hx, top, hz }, { s * hx, bot, hz }, { s * hx, bot, -hz } };
                Vector2 ux[4] = { { -hz / bt, -top / bt }, { hz / bt, -top / bt }, { hz / bt, -bot / bt }, { -hz / bt, -bot / bt } };
                texQuadShaded(brick.id, px, ux, cs);
            }
            if (s * cam.z < hz && s * pl.z < hz) {
                Vector3 pz[4] = { { -hx, top, s * hz }, { hx, top, s * hz }, { hx, bot, s * hz }, { -hx, bot, s * hz } };
                Vector2 uz[4] = { { -hx / bt, -top / bt }, { hx / bt, -top / bt }, { hx / bt, -bot / bt }, { -hx / bt, -bot / bt } };
                texQuadShaded(brick.id, pz, uz, cs);
            }
        }
        Vector3 fb[4] = { { -hx, bot, -hz }, { hx, bot, -hz }, { hx, bot, hz }, { -hx, bot, hz } };
        Vector2 uv0[4] = {};
        texQuad(rlGetTextureIdDefault(), fb, uv0, BLACK);
        rlSetTexture(0);
        rlDrawRenderBatchActive();
        rlEnableBackfaceCulling();
        setLit(false);
    }
    // Grille du fond qui pulse, lignes en z qui defilent
    const Color grid = ColorAlpha(kVoidGrid, 0.55f + 0.3f * std::sin(clock * 2.5f));
    const float gy = bot + 0.01f;
    for (float x = std::ceil(-hx); x <= hx; x += 1.f) DrawLine3D({ x, gy, -hz }, { x, gy, hz }, grid);
    for (float z = -hz + std::fmod(clock * 0.6f, 1.f); z <= hz; z += 1.f) DrawLine3D({ -hx, gy, z }, { hx, gy, z }, grid);

    // Petits cubes de donnees qui remontent et s'effacent ; sous un solide enterre (cave du niveau 5,
    // puits) ils s'arretent avant
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    for (int i = 0; i < kVoidBits; ++i) {
        float x = -hx + 2.f * hx * hash01(i * 13 + 1), z = -hz + 2.f * hz * hash01(i * 17 + 5);
        float stop = kVoidBitTop;
        for (const Entity& e : w.entities) {
            float eTop = e.pos.y + e.size.y / 2;
            if (!e.solid || eTop > -0.5f) continue;
            if (std::fabs(x - e.pos.x) * 2 < e.size.x + 0.2f && std::fabs(z - e.pos.z) * 2 < e.size.z + 0.2f)
                stop = std::fmin(stop, e.pos.y - e.size.y / 2 - 0.3f);
        }
        if (stop <= bot + 1.f) continue;
        float life = 4.f + 3.f * hash01(i * 7 + 2);
        float p = std::fmod(clock / life + hash01(i), 1.f);
        float y = bot + 0.5f + p * (stop - bot - 0.5f);
        Color c = i % 2 ? Color{ 255, 60, 60, 255 } : Color{ 80, 200, 255, 255 };
        float a = std::sin(p * PI) * (0.6f + 0.4f * std::sin(clock * 9.f + i));
        DrawCube({ x, y, z }, kVoidBitSize, kVoidBitSize, kVoidBitSize, ColorAlpha(c, a));
    }
    EndBlendMode();
    rlEnableDepthMask();
}

// --- Pieges et plateformes mobiles : acier, rayures jaune / noir ---
constexpr float kStripeTile = 0.4f;          // m couverts par le motif de rayures
const Color kStripeYellow = { 240, 190, 30, 255 };
const Color kSteel = { 90, 95, 108, 255 };
const Color kSteelFrozen = { 105, 125, 165, 255 };
const Color kSteelEdge = { 40, 42, 50, 255 };
const Color kFrozenGlow = { 90, 170, 255, 255 };
constexpr float kPressBand = 0.4f;           // m de rayures en bas de la presse
constexpr float kLaserSpacing = 0.4f;        // m entre deux faisceaux
constexpr float kLaserRail = 0.2f;           // emetteurs en haut et en bas du plan
const Color kPlatformSteel = { 110, 115, 125, 255 };
constexpr float kPlatformBorder = 0.12f;
Texture2D stripes{};

Texture2D makeStripes()
{
    Image img = GenImageColor(64, 64, BLACK);
    Color* px = (Color*)img.data;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x)
            if (((x + y) / 16) % 2 == 0) px[y * 64 + x] = kStripeYellow;
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&tex);
    SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(tex, TEXTURE_WRAP_REPEAT);
    return tex;
}

// Texture blanche de rlgl : boite unie avec l'ombrage par face de drawTexturedBox
Texture2D whiteTexture()
{
    Texture2D t{};
    t.id = rlGetTextureIdDefault();
    t.width = t.height = 1;
    t.mipmaps = 1;
    t.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    return t;
}

// Quad horizontal a la hauteur y, coordonnees de texture en metres monde
void flatQuad(unsigned int texId, float x0, float x1, float z0, float z1, float y, float tile, Color c)
{
    Vector3 q[4] = { { x0, y, z0 }, { x1, y, z0 }, { x1, y, z1 }, { x0, y, z1 } };
    Vector2 uv[4] = { { x0 / tile, z0 / tile }, { x1 / tile, z0 / tile }, { x1 / tile, z1 / tile }, { x0 / tile, z1 / tile } };
    texQuad(texId, q, uv, c);
}

// Presse : corps en acier, bande a rayures en bas, lisere rouge qui pulse ; au sol, l'emprise
// d'ecrasement apparait quand la presse est en haut (elle va retomber)
void drawPress(const Entity& e, float t, bool frozen)
{
    const float bottom = e.pos.y - e.size.y / 2, top = e.pos.y + e.size.y / 2;
    const float band = std::fmin(kPressBand, e.size.y * 0.3f);
    Entity body = e, stripe = e;
    body.pos.y = (bottom + band + top) / 2;
    body.size.y = top - bottom - band;
    stripe.pos.y = bottom + band / 2;
    stripe.size.y = band;
    drawTexturedBox(body, whiteTexture(), 1.f, 1.f, frozen ? kSteelFrozen : kSteel);
    drawTexturedBox(stripe, stripes, kStripeTile);
    Vector3 c = { e.pos.x, body.pos.y, e.pos.z };
    DrawCubeWires(c, body.size.x, body.size.y, body.size.z, kSteelEdge);
    float pulse = frozen ? 0.6f : 0.5f + 0.5f * std::sin(t * 10.f);
    Color lip = frozen ? kFrozenGlow : Color{ (unsigned char)(140 + 115 * pulse), 30, 24, 255 };
    DrawCube({ e.pos.x, bottom + band + 0.04f, e.pos.z }, e.size.x + 0.02f, 0.08f, e.size.z + 0.02f, lip);

    // Emprise au sol (position de repos), plus marquee quand la presse est haute
    float up = e.travel.y != 0.f ? (e.pos.y - e.origin.y) / e.travel.y : 0.f;
    float a = std::fmin(1.f, std::fmax(0.f, 0.3f + 0.5f * up));
    float floorY = e.origin.y - e.size.y / 2 + 0.012f;
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    flatQuad(stripes.id, e.origin.x - e.size.x / 2, e.origin.x + e.size.x / 2, e.origin.z - e.size.z / 2,
             e.origin.z + e.size.z / 2, floorY, kStripeTile, { 255, 255, 255, (unsigned char)(255 * a) });
    rlSetTexture(0);
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
    rlEnableDepthMask();
}

// Laser : rails emetteurs en haut et en bas, faisceaux horizontaux lumineux, plan qui scintille
// (bleu et immobile si fige). Additif, sans ecriture de profondeur : ne masque rien.
void drawLaser(const Entity& e, float t, bool frozen)
{
    const bool alongX = e.size.x >= e.size.z;
    const float bottom = e.pos.y - e.size.y / 2, top = e.pos.y + e.size.y / 2;
    const float hl = (alongX ? e.size.x : e.size.z) / 2, thin = alongX ? e.size.z : e.size.x;
    const float rail = std::fmin(kLaserRail, e.size.y * 0.1f);
    const Color core = frozen ? Color{ 200, 230, 255, 255 } : Color{ 255, 210, 210, 255 };
    const Color glow = frozen ? kFrozenGlow : Color{ 255, 30, 30, 255 };
    const float flick = frozen ? 1.f : 0.8f + 0.2f * std::sin(t * 40.f);
    auto at = [&](float s, float y) {
        return alongX ? Vector3{ e.pos.x + s, y, e.pos.z } : Vector3{ e.pos.x, y, e.pos.z + s };
    };
    const float sx = alongX ? e.size.x : thin, sz = alongX ? thin : e.size.z;
    for (float y : { bottom + rail / 2, top - rail / 2 }) {
        DrawCube(at(0.f, y), sx, rail, sz, { 50, 52, 60, 255 });
        DrawCubeWires(at(0.f, y), sx, rail, sz, glow);
    }
    std::vector<float> beams;
    for (float y = bottom + rail + kLaserSpacing / 2; y < top - rail; y += kLaserSpacing) beams.push_back(y);
    for (float y : beams) DrawCylinderEx(at(-hl, y), at(hl, y), 0.025f, 0.025f, 6, core);
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    for (float y : beams) DrawCylinderEx(at(-hl, y), at(hl, y), 0.09f, 0.09f, 8, ColorAlpha(glow, 0.35f * flick));
    DrawCube({ e.pos.x, e.pos.y, e.pos.z }, e.size.x, e.size.y - 2 * rail, e.size.z, ColorAlpha(glow, 35.f / 255.f * flick));
    EndBlendMode();
    rlEnableDepthMask();
}

// Triangle visible des deux cotes
void drawTwoSided(Vector3 a, Vector3 b, Vector3 c, Color col)
{
    DrawTriangle3D(a, b, c, col);
    DrawTriangle3D(a, c, b, col);
}

// Chevron plat ">" : pointe vers d, demi-largeur selon side, epaisseur w
void drawChevron(Vector3 c, Vector3 d, Vector3 side, float s, float w, Color col)
{
    auto p = [&](float kd, float ks) { return Vector3{ c.x + d.x * kd + side.x * ks, c.y + d.y * kd + side.y * ks, c.z + d.z * kd + side.z * ks }; };
    Vector3 T = p(s / 2, 0.f), N = p(s / 2 - w, 0.f);
    Vector3 L = p(-s / 2, s / 2), L2 = p(-s / 2 - w, s / 2), R = p(-s / 2, -s / 2), R2 = p(-s / 2 - w, -s / 2);
    drawTwoSided(T, L, L2, col); drawTwoSided(T, L2, N, col);
    drawTwoSided(T, N, R2, col); drawTwoSided(T, R2, R, col);
}

// Plateforme mobile : acier, bordure a rayures, feux d'angle qui clignotent (bleus si fige),
// chevrons dans le sens du mouvement du moment
void drawMovingPlatform(const Entity& e, float t, bool frozen)
{
    setLit(true);
    drawTexturedBox(e, whiteTexture(), 1.f, 1.f, kPlatformSteel);
    const float x0 = e.pos.x - e.size.x / 2, x1 = e.pos.x + e.size.x / 2;
    const float z0 = e.pos.z - e.size.z / 2, z1 = e.pos.z + e.size.z / 2;
    const float top = e.pos.y + e.size.y / 2, b = kPlatformBorder;
    rlDisableBackfaceCulling();
    flatQuad(stripes.id, x0, x1, z0, z1, top + 0.004f, kStripeTile, WHITE);
    flatQuad(rlGetTextureIdDefault(), x0 + b, x1 - b, z0 + b, z1 - b, top + 0.008f, 1.f, ColorBrightness(kPlatformSteel, 0.1f));
    rlSetTexture(0);
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
    DrawCubeWires({ e.pos.x, e.pos.y, e.pos.z }, e.size.x, e.size.y, e.size.z, kSteelEdge);
    setLit(false);   // feux et chevrons : ils brillent

    bool lit = std::fmod(t * 2.f, 1.f) < 0.5f;
    Color lamp = frozen ? kFrozenGlow : lit ? Color{ 255, 170, 40, 255 } : Color{ 90, 55, 15, 255 };
    for (float x : { x0 + 0.08f, x1 - 0.08f })
        for (float z : { z0 + 0.08f, z1 - 0.08f }) DrawSphereEx({ x, top + 0.05f, z }, 0.06f, 6, 8, lamp);

    if (frozen || e.period <= 0.f) return;
    float s = std::sin(2.f * PI * (moverTime / e.period + e.phase));
    float len = std::sqrt(e.travel.x * e.travel.x + e.travel.y * e.travel.y + e.travel.z * e.travel.z);
    if (std::fabs(s) < 0.1f || len <= 0.f) return;   // aux extremites : presque a l'arret
    float k = (s > 0 ? 1.f : -1.f) / len;
    Vector3 d = { e.travel.x * k, e.travel.y * k, e.travel.z * k };
    Color col = ColorAlpha({ 255, 190, 60, 255 }, 0.45f + 0.25f * std::sin(t * 6.f));
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    if (std::fabs(d.y) < 0.5f) {   // horizontale : deux chevrons sur le dessus
        Vector3 side = { -d.z, 0.f, d.x };
        for (float o : { -0.3f, 0.2f })
            drawChevron({ e.pos.x + d.x * o, top + 0.012f, e.pos.z + d.z * o }, d, side, 0.5f, 0.12f, col);
    } else {   // ascenseur : un chevron vers le haut ou le bas sur chaque face
        float hy = std::fmin(0.4f, e.size.y * 0.8f);
        drawChevron({ x0 - 0.01f, e.pos.y, e.pos.z }, d, { 0.f, 0.f, 1.f }, hy, hy * 0.25f, col);
        drawChevron({ x1 + 0.01f, e.pos.y, e.pos.z }, d, { 0.f, 0.f, 1.f }, hy, hy * 0.25f, col);
        drawChevron({ e.pos.x, e.pos.y, z0 - 0.01f }, d, { 1.f, 0.f, 0.f }, hy, hy * 0.25f, col);
        drawChevron({ e.pos.x, e.pos.y, z1 + 0.01f }, d, { 1.f, 0.f, 0.f }, hy, hy * 0.25f, col);
    }
    EndBlendMode();
    rlEnableDepthMask();
}

float distance3(Vector3 a, Vector3 b)
{
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Lumieres de l'image : lutin, foyer et ecran de la finale d'abord, puis pieges, cheminees et cadeaux
// les plus proches du lutin (kMaxLights au plus). Envoie aussi camera, brouillard et sol de reference.
// allDelivered : finale en phase 2 (l'ecran vacille).
void updateLights(const World& w, const Camera3D& camera, float t, bool allDelivered)
{
    struct Light { Vector3 pos; float radius; Vector3 col; float key; bool gift = false; };   // key : priorite
    std::vector<Light> lights;
    const Vector3 pl = { w.player.pos.x, w.player.pos.y, w.player.pos.z };
    auto key = [&](Vector3 p) { return distance3(p, pl); };
    auto scaled = [](Vector3 c, float k) { return Vector3{ c.x * k, c.y * k, c.z * k }; };

    const float up = w.gravity >= 0.f ? 1.f : -1.f;   // gravite inversee : la lumiere reste au-dessus de sa tete
    lights.push_back({ { pl.x, pl.y + up * kElfLightHeight, pl.z }, kElfRadius, kElfLight, -3.f });
    if (hasHearth) {
        const Vector3& f = fireplaceFeet;
        float flicker = 0.85f + 0.1f * std::sin(t * 7.f) + 0.05f * std::sin(t * 17.f + 1.f);
        Vector3 fire = { f.x, f.y + kFireplaceHeight * (kFireBottom + kFireHeight * 0.4f), f.z + 0.8f };
        lights.push_back({ fire, kHearthRadius, scaled(kHearthLight, flicker), -2.f });
    }
    float ground = 0.f;   // sol le plus bas (cave du niveau 5) : rien n'y est assombri
    for (const Entity& e : w.entities) {
        Vector3 p = { e.pos.x, e.pos.y, e.pos.z };
        if (e.visible && e.period <= 0.f && isWalkableFloor(e)) ground = std::fmin(ground, e.pos.y + e.size.y / 2);
        if (e.model == kScreenModel) {   // finale : lumiere bleue devant l'ecran (vers -x), violette en phase 2
            float k = allDelivered ? 0.7f + 0.3f * std::sin(t * 2.f * PI * 1.5f) : 1.f;
            Vector3 c = allDelivered ? Vector3{ 0.3f, 0.12f, 0.5f } : kScreenLight;
            lights.push_back({ { e.pos.x - e.size.x / 2 - 2.5f, e.pos.y, e.pos.z }, kScreenRadius, scaled(c, k), -1.f });
        } else if (e.kind == Kind::Hazard) {
            // Presse : sur la zone d'ecrasement (position de repos) ; laser : bas du plan, a hauteur du lutin
            float low = e.travel.y != 0.f ? e.origin.y - e.size.y / 2 + 0.3f : e.pos.y - e.size.y / 2 + 1.f;
            Vector3 at = { p.x, std::fmin(low, p.y), p.z };
            Vector3 c = w.frozen ? kHazardFrozenLight : scaled(kHazardLight, 0.75f + 0.25f * std::sin(t * 6.f + p.x));
            lights.push_back({ at, kHazardRadius, c, key(at) });
        } else if (e.kind == Kind::Chimney && e.visible) {
            if (e.used) lights.push_back({ p, kDeliveredRadius, kDeliveredLight, key(p) });
            else if (w.carryingGift)
                lights.push_back({ p, kTargetRadius, scaled(kTargetLight, 0.75f + 0.25f * std::sin(t * 4.f)), key(p) });
        } else if (e.kind == Kind::Gift && e.visible) {
            Vector3 c = { p.x, p.y - e.size.y / 2 + giftBob(e, t) + kGiftSpriteHeight / 2, p.z };
            bool merged = false;   // pile de cadeaux : une seule lumiere
            for (const Light& l : lights) merged = merged || (l.gift && distance3(l.pos, c) < 1.2f);
            if (!merged) lights.push_back({ c, kGiftRadius, kGiftLight, key(c), true });
        }
    }
    std::stable_sort(lights.begin(), lights.end(), [](const Light& a, const Light& b) { return a.key < b.key; });

    float pos[kMaxLights * 4] = {}, col[kMaxLights * 3] = {};
    const int n = (int)std::min(lights.size(), (size_t)kMaxLights);
    for (int i = 0; i < n; ++i) {
        const Light& l = lights[i];
        pos[i * 4] = l.pos.x; pos[i * 4 + 1] = l.pos.y; pos[i * 4 + 2] = l.pos.z; pos[i * 4 + 3] = l.radius;
        col[i * 3] = l.col.x; col[i * 3 + 1] = l.col.y; col[i * 3 + 2] = l.col.z;
    }
    const float focus = distance3(camera.position, camera.target);   // brouillard au-dela de la cible
    const Vector3 fog = { focus + kFogNear, focus + kFogFar, kFogMax };
    const Vector2 depth = { ground, kDepthDark };
    const Shader& s = worldShader;
    SetShaderValue(s, locs.camPos, &camera.position, SHADER_UNIFORM_VEC3);
    SetShaderValue(s, locs.lightCount, &n, SHADER_UNIFORM_INT);
    SetShaderValueV(s, locs.lightPos, pos, SHADER_UNIFORM_VEC4, n);
    SetShaderValueV(s, locs.lightCol, col, SHADER_UNIFORM_VEC3, n);
    SetShaderValue(s, locs.fog, &fog, SHADER_UNIFORM_VEC3);
    SetShaderValue(s, locs.ground, &depth, SHADER_UNIFORM_VEC2);
}
}

void loadLevel()
{
    giftSheet = loadSpriteSheet("assets/gifts-sideprofil.png", kGiftCols, kGiftRows);
    chimneySheet = loadSpriteAtlas("assets/piped/up-piped.png", kChimneyRegions);
    decorSheet = loadSpriteAtlas("assets/piped/piped.png", kDecorRegions, kDecorAlphaCut);
    fireSheet = loadSpriteSheet("assets/piped/piped.png", 6, 1, kDecorAlphaCut, kFireArea);
    const BackdropKey treeKey;
    treeSheet = loadSpriteAtlas("assets/decorations/tree.png", kTreeRegions, kGlowAlphaCut, &treeKey);
    windowSheet = loadSpriteAtlas("assets/decorations/window.png", { { 0, 0, 1243, 1266 } });
    for (int i = 0; i < kGarlandSheets; ++i)
        garlandSheets[i] = loadSpriteAtlas(kGarlandPaths[i], kGarlandRegions[i], kGlowAlphaCut);
    for (int i = 0; i < kCarpets; ++i) carpets[i] = makeCarpet(kCarpetBases[i]);
    missingTex = makeMissingTexture();
    stripes = makeStripes();
    glowTex = makeGlow();
    wood = makeWood();
    brick = makeBrick();
    shingles = makeShingles();
    screenTex = makeScreen();
    loadWorldShader();
}

void unloadLevel()
{
    unloadSpriteSheet(giftSheet);
    unloadSpriteSheet(chimneySheet);
    unloadSpriteSheet(decorSheet);
    unloadSpriteSheet(fireSheet);
    unloadSpriteSheet(treeSheet);
    unloadSpriteSheet(windowSheet);
    for (SpriteSheet& g : garlandSheets) unloadSpriteSheet(g);
    for (Texture2D& c : carpets) { UnloadTexture(c); c = {}; }
    UnloadTexture(missingTex);
    missingTex = {};
    UnloadTexture(stripes);
    stripes = {};
    UnloadTexture(glowTex);
    glowTex = {};
    UnloadTexture(wood);
    UnloadTexture(brick);
    UnloadTexture(shingles);
    UnloadTexture(screenTex);
    screenTex = {};
    wood = {};
    brick = {};
    shingles = {};
    unloadWorldShader();
}

void setWorldLighting(bool on) { lightingWanted = on; }

void drawGift(const Camera3D& camera, int variant, Vector3 bottom, Vector3 up)
{
    int i = variant % (kGiftCols * kGiftRows);
    drawSpriteBillboard(camera, giftSheet, i % kGiftCols, i / kGiftCols, bottom, kGiftSpriteHeight, up);
}

void drawLevel(const World& w, const Camera3D& camera)
{
    std::vector<Vector3> usedChimneys;
    const float t = (float)GetTime();
    updateCutAway(camera.position, w.player.pos);
    std::vector<const Entity*> glass, sprites, lasers;
    const int chimneys = chimneyCount(w);
    const bool allDelivered = chimneys > 0 && chimneysDelivered(w) == chimneys;   // finale : phase 2
    // Eclairage par shader : geometrie seulement, jamais en fil de fer (TEXTURE_NOT_FOUND reste tres lisible)
    litFrame = worldShaderOk && lightingWanted && w.texturesVisible;
    if (litFrame) updateLights(w, camera, t, allDelivered);
    // Piege fige : il tremble, comme s'il forcait pour repartir
    auto shaken = [&](const Entity& e) {
        Entity shown = e;
        if (w.frozen) {
            float ph = t * 47.f + e.pos.x;
            shown.pos.x += std::sin(ph) * 0.025f;
            shown.pos.z += std::cos(ph * 1.3f) * 0.025f;
        }
        return shown;
    };
    for (const Entity& e : w.entities) {
        if (cutAway(w, e)) continue;   // vue en coupe : mur exterieur entre la camera et la piece
        Vector3 p = { e.pos.x, e.pos.y, e.pos.z };
        Color c = colorOf(e.kind);
        if (!w.texturesVisible) {
            // Glitch textures : plus que des aretes... et la geometrie cachee apparait
            if (!e.visible) {
                if (e.solid && !isChimneyBody(w, e)) drawRevealedPlatform(e, t);
                continue;
            }
            if (isWalkableFloor(e)) drawMissingFloor(e);   // damier "texture manquante" : le sol se distingue du vide
            DrawCubeWires(p, e.size.x, e.size.y, e.size.z, wireColorOf(e.kind));
            continue;
        }
        if (!e.visible) continue;
        // Sprites apres la geometrie eclairee (drawQuad coupe le shader)
        if (e.kind == Kind::Gift || e.kind == Kind::Chimney) { sprites.push_back(&e); continue; }
        if (e.kind == Kind::Wall && e.model == kFireplaceModel) continue;   // foyer : dessine en sprite
        if (e.model == kScreenModel) { setLit(false); drawScreen(e, t, allDelivered); continue; }   // finale : il brille
        if (e.model == kGlassModel) { glass.push_back(&e); continue; }               // dessinees a la fin
        setLit(true);   // geometrie
        if (e.kind == Kind::Reindeer) { drawReindeer(p, e, c); continue; }
        if (e.kind == Kind::Hazard) {
            if (e.travel.y != 0.f) drawPress(shaken(e), t, w.frozen);   // presse, broyeur : monte et retombe
            else lasers.push_back(&e);                                  // laser qui balaie : effet lumineux, apres
            continue;
        }
        if (e.kind == Kind::Wall) {
            if (e.model == kCoughModel && serverCoughs(w, t)) {   // niveau 0 : le serveur tousse deja
                setLit(false);
                DrawCubeWires(p, e.size.x, e.size.y, e.size.z, LIME);
                continue;
            }
            if (w.noclip) {
                // COLLISION_NOT_FOUND : bois fantome cyan, aretes qui pulsent (la brique reste solide).
                // Effet de glitch qui brille : hors eclairage, aussi vif au fond de la piece.
                setLit(false);
                drawTexturedBox(e, wood, kWoodTile, 1.f, kNoclipWood);
                // Lueur ajoutee par-dessus le bois : memes sommets que le bois (meme profondeur, pas de
                // scintillement en vue rasante, contrairement a DrawCube)
                BeginBlendMode(BLEND_ADDITIVE);
                rlDisableDepthMask();
                drawTexturedBox(e, whiteTexture(), 1.f, 1.f, kNoclipGlow);
                EndBlendMode();
                rlEnableDepthMask();
                DrawCubeWires(p, e.size.x, e.size.y, e.size.z, ColorAlpha(kNoclipEdge, 0.6f + 0.4f * std::sin(t * 6.f)));
            } else {
                drawWoodBox(e);
                DrawCubeWires(p, e.size.x, e.size.y, e.size.z, { 70, 42, 24, 255 });
            }
            continue;
        }
        if (e.kind == Kind::Floor && e.period > 0.f) { drawMovingPlatform(e, t, w.frozen); continue; }
        if (e.kind == Kind::Floor) {
            // Indestructible : brique (moquette par-dessus les sols, lambris sous le plafond)
            drawTexturedBox(e, brick, kBrickTile);
            if (isWalkableFloor(e)) drawCarpet(e);
            DrawCubeWires(p, e.size.x, e.size.y, e.size.z, kBrickEdge);
            continue;
        }
        DrawCube(p, e.size.x, e.size.y, e.size.z, c);
        DrawCubeWires(p, e.size.x, e.size.y, e.size.z, ColorBrightness(c, -0.4f));
    }
    setLit(false);

    for (const Entity* s : sprites) {
        const Entity& e = *s;
        Vector3 p = { e.pos.x, e.pos.y, e.pos.z };
        if (e.kind == Kind::Gift) {
            // Cadeau qui flotte doucement (chacun a son rythme) et respire un peu
            drawGift(camera, e.model, { p.x, p.y - e.size.y / 2 + giftBob(e, t), p.z });
            continue;
        }
        // Cheminee : sprite pose sur sa base, ou la tete en bas si elle pend du plafond ; vert une fois livree
        float side = isCeilingMounted(e) ? -1.f : 1.f;
        Vector3 base = { p.x, p.y - side * (e.size.y / 2), p.z };
        drawSpriteBillboard(camera, chimneySheet, e.model, 0, base, e.size.y, { 0.f, side, 0.f },
                            e.used ? kDeliveredTint : WHITE);
        if (e.used && side > 0.f) usedChimneys.push_back({ p.x, p.y + e.size.y / 2, p.z });   // fumee apres le decor
    }
    for (const Entity* l : lasers) drawLaser(shaken(*l), t, w.frozen);   // additif : apres ce qu'il traverse

    if (!w.texturesVisible) { drawVoid(w, camera, true); return; }   // glitch textures : plus de sprites de decor
    drawGroundShadows(w, t);
    drawHouse(w, t);
    drawVoid(w, camera, false);
    if (hasHearth) drawFireplace(t);
    drawWindows(t);
    drawDecor(camera, t);
    drawGlows(w, camera, t);
    // Cheminees livrees : elles fument (chacune decalee dans le temps)
    for (size_t i = 0; i < usedChimneys.size(); ++i) drawSmoke(usedChimneys[i], w.frozen ? 0.f : t + i * 1.3f);
    drawGlass(glass);   // transparent : apres tout le reste du niveau
}

void drawGlow(const Camera3D& camera, Vector3 pos, float size, Color color)
{
    if (glowTex.id == 0) return;
    beginGlow();
    DrawBillboard(camera, glowTex, pos, size, color);
    endGlow();
}

namespace {
bool overlapBox(const Entity& a, const Entity& b, float shrink = 0.f)
{
    return std::fabs(a.pos.x - b.pos.x) * 2 < a.size.x + b.size.x - shrink
        && std::fabs(a.pos.y - b.pos.y) * 2 < a.size.y + b.size.y - shrink
        && std::fabs(a.pos.z - b.pos.z) * 2 < a.size.z + b.size.z - shrink;
}

// Le lutin est-il pose sur cette boite (du cote ou la gravite le plaque) ?
bool standsOn(const World& w, const Entity& e)
{
    const Entity& p = w.player;
    bool xz = std::fabs(p.pos.x - e.pos.x) * 2 < p.size.x + e.size.x
           && std::fabs(p.pos.z - e.pos.z) * 2 < p.size.z + e.size.z;
    if (!xz) return false;
    float gap = w.gravity >= 0 ? (p.pos.y - p.size.y / 2) - (e.pos.y + e.size.y / 2)
                               : (e.pos.y - e.size.y / 2) - (p.pos.y + p.size.y / 2);
    return gap > -0.1f && gap < 0.1f;
}
}

bool updateMovers(World& w, float dt)
{
    if (w.frozen) return false;   // THREAD_DEADLOCK
    moverTime += dt;
    bool crushed = false;
    for (Entity& e : w.entities) {
        if (e.period <= 0.f) continue;
        float t = 0.5f - 0.5f * std::cos(2.f * PI * (moverTime / e.period + e.phase));
        Vec3 next = { e.origin.x + e.travel.x * t, e.origin.y + e.travel.y * t, e.origin.z + e.travel.z * t };
        Vec3 d = { next.x - e.pos.x, next.y - e.pos.y, next.z - e.pos.z };
        bool carry = e.solid && standsOn(w, e);
        e.pos = next;
        Entity& p = w.player;
        Vec3 before = p.pos;
        if (carry) {
            // Plateforme : emporte le lutin pose dessus
            p.pos.x += d.x; p.pos.y += d.y; p.pos.z += d.z;
        } else if (e.solid && overlapBox(p, e)) {
            // Bloc qui percute le lutin : on le sort par l'axe le plus court (dessus si la
            // plateforme monte sous lui, dessous ou sur le cote sinon)
            float px = (p.size.x + e.size.x) / 2 - std::fabs(p.pos.x - e.pos.x);
            float py = (p.size.y + e.size.y) / 2 - std::fabs(p.pos.y - e.pos.y) + 0.001f;
            float pz = (p.size.z + e.size.z) / 2 - std::fabs(p.pos.z - e.pos.z);
            if (py <= px && py <= pz) p.pos.y += (p.pos.y < e.pos.y ? -py : py);
            else if (px < pz) p.pos.x += (p.pos.x < e.pos.x ? -px : px);
            else p.pos.z += (p.pos.z < e.pos.z ? -pz : pz);
        } else {
            continue;
        }
        // Jamais pousse ou emporte dans un autre solide (mur exterieur, sol) : on cherche une place
        // libre, sinon il est ecrase
        if (playerStuck(w)) {
            p.pos = before;
            if (!unstickPlayer(w)) crushed = true;
        }
    }
    return crushed;
}

bool touchesHazard(const World& w)
{
    for (const Entity& e : w.entities)
        if (e.kind == Kind::Hazard && overlapBox(w.player, e, 0.1f)) return true;
    return false;
}
