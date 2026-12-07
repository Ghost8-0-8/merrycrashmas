#include "level/level.hpp"
#include "raylib.h"
#include <cmath>

// Conventions des niveaux :
// - Kind::Floor = indestructible (sol, plafond, baies serveur) : jamais traversable, meme en noclip.
// - Kind::Wall  = mur normal : traversable avec COLLISION_NOT_FOUND.
// - Un trou dans le sol ou le plafond = on sort du niveau = retour au depart.
// - Entite solide et invisible = plateforme cachee, revelee par TEXTURE_NOT_FOUND.
// - Renne : vel = direction de l'escalier cree par REINDEER_OVERFLOW (+0,8 m par copie).

namespace {
constexpr float kThick = 1.f;   // epaisseur sol, plafond, murs exterieurs

// --- Etat du niveau courant ---
int current = 0;
Vec3 spawn{};
std::vector<Vec3> pile;
Vec3 roomMin{}, roomMax{};   // interieur de la piece (pose par shell)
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

// Murs exterieurs (normaux : en noclip on peut sortir... et tomber dans le vide)
// Limites interieures de la piece (utilisees par le glitch monde qui boucle)
void setRoom(float hx, float hz, float h)
{
    roomMin = { -hx, 0.f, -hz };
    roomMax = { hx, h, hz };
}

void shell(std::vector<Entity>& E, float hx, float hz, float h)
{
    setRoom(hx, hz, h);
    add(E, Kind::Wall, -hx - kThick, -hx, 0, h, -hz, hz);
    add(E, Kind::Wall, hx, hx + kThick, 0, h, -hz, hz);
    add(E, Kind::Wall, -hx, hx, 0, h, -hz - kThick, -hz);
    add(E, Kind::Wall, -hx, hx, 0, h, hz, hz + kThick);
}

// Cheminee = corps solide invisible (collision) + zone de livraison de meme taille (dessinee)
void chimney(std::vector<Entity>& E, Vec3 pos, Vec3 size)
{
    Entity body = box(Kind::Wall, pos, size);
    body.visible = false;
    E.push_back(body);
    E.push_back(box(Kind::Chimney, pos, size));
}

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

Entity gift(Vec3 s) { return box(Kind::Gift, { s.x, s.y + 0.25f, s.z }, { 0.5f, 0.5f, 0.5f }); }

void begin(World& w, Vec3 start, std::vector<Vec3> giftPile)
{
    w.entities.clear();
    spawn = start;
    pile = std::move(giftPile);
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
    chimney(E, { 8.5f, 1.f, -5.5f }, { 1.5f, 2.f, 1.5f });     // au sol

    // Escalier de caisses vers un gros bloc
    add(E, Kind::Wall, 0.75f, 2.25f, 0, 1.0f, 3, 5);
    add(E, Kind::Wall, 2.25f, 3.75f, 0, 1.8f, 3, 5);
    add(E, Kind::Wall, 3.75f, 8.75f, 0, 2.6f, 2.75f, 5.25f);
    chimney(E, { 7.5f, 3.6f, 4.f }, { 1.5f, 2.f, 1.5f });      // sur le bloc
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

    chimney(E, { -2.f, 7.f, -5.f }, { 2.f, 2.f, 2.f });        // C1 : accrochee au plafond

    // Mur de 5,8 m sans porte : on passe par le plafond (2,2 m de vide au-dessus)
    add(E, Kind::Wall, 3.75f, 4.25f, 0, 5.8f, -8, 8);
    chimney(E, { 10.f, 1.f, 0.f }, { 1.5f, 2.f, 1.5f });       // C2 : derriere le mur

    // Pilier de 5 m : marcher au plafond au-dessus, couper la gravite, retomber dessus
    add(E, Kind::Wall, 6.5f, 9.5f, 0, 5.f, -7, -4);
    chimney(E, { 8.9f, 6.f, -6.4f }, { 1.2f, 2.f, 1.2f });     // C3 : sur le pilier
}

// ---------------------------------------------------------------------------
// Niveau 2 : + COLLISION_NOT_FOUND. Reserve fermee, salle suspendue, baies serveur.
// ---------------------------------------------------------------------------
void level2(World& w)
{
    auto& E = w.entities;
    const float h = 8.f;
    begin(w, { -10.f, 0.6f, 0.f }, { { -10.f, 0, 5.f }, { -11.f, 0, 6.f }, { -9.f, 0, 6.5f } });
    floorRect(E, -12, 12, -8, 8);
    ceilingRect(E, h, -12, 12, -8, 8);
    shell(E, 12, 8, h);

    // C1 : reserve fermee jusqu'au plafond -> noclip
    add(E, Kind::Wall, 5.75f, 6.25f, 0, h, -8, -2);
    add(E, Kind::Wall, 6.f, 12.f, 0, h, -2.25f, -1.75f);
    chimney(E, { 9.5f, 1.f, -5.5f }, { 1.5f, 2.f, 1.5f });

    // C2 : salle suspendue (sol indestructible a 4 m, murs normaux jusqu'au plafond)
    // -> gravite pour monter au plafond, noclip pour entrer, gravite coupee pour atterrir
    add(E, Kind::Floor, -4.f, 2.f, 3.8f, 4.2f, -8, -3);
    add(E, Kind::Wall, -4.25f, -3.75f, 4.2f, h, -8, -3);
    add(E, Kind::Wall, 1.75f, 2.25f, 4.2f, h, -8, -3);
    add(E, Kind::Wall, -4.f, 2.f, 4.2f, h, -3.25f, -2.75f);
    chimney(E, { -1.f, 5.2f, -6.f }, { 1.5f, 2.f, 1.5f });

    // C3 : coin ferme par des baies serveur indestructibles (0-3 m) surmontees de murs normaux
    // -> passer en haut : gravite + noclip
    add(E, Kind::Floor, 4.f, 12.f, 0, 3.f, 2.75f, 3.25f);
    add(E, Kind::Wall, 4.f, 12.f, 3.f, h, 2.75f, 3.25f);
    add(E, Kind::Floor, 3.75f, 4.25f, 0, 3.f, 3.25f, 8.f);
    add(E, Kind::Wall, 3.75f, 4.25f, 3.f, h, 3.25f, 8.f);
    chimney(E, { 9.f, 1.f, 6.f }, { 1.5f, 2.f, 1.5f });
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

    chimney(E, { 11.f, 1.f, -5.f }, { 1.5f, 2.f, 1.5f });      // C1 : de l'autre cote

    // C2 : pilier de 5 m -> traverser + plafond
    add(E, Kind::Wall, 8.f, 11.f, 0, 5.f, 0.5f, 3.5f);
    chimney(E, { 10.4f, 6.f, 2.9f }, { 1.2f, 2.f, 1.2f });

    // C3 : reserve fermee -> traverser + noclip
    add(E, Kind::Wall, 9.75f, 10.25f, 0, h, 5.5f, 8.f);
    add(E, Kind::Wall, 10.f, 14.f, 0, h, 5.25f, 5.75f);
    chimney(E, { 12.f, 1.f, 7.f }, { 1.5f, 2.f, 1.5f });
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
    chimney(E, { 1.f, h - 1.f, -6.6f }, { 1.2f, 2.f, 1.2f });   // C2 : gravite + textures

    chimney(E, { 13.f, 1.f, -4.f }, { 1.5f, 2.f, 1.5f });        // C1 : textures

    // C3 : reserve fermee sur l'autre rive -> textures + noclip
    add(E, Kind::Wall, 9.75f, 10.25f, 0, h, 4.f, 8.f);
    add(E, Kind::Wall, 10.f, 14.f, 0, h, 3.75f, 4.25f);
    chimney(E, { 12.f, 1.f, 6.f }, { 1.5f, 2.f, 1.5f });

    // C4 : corniche a 4,2 m -> textures + rennes (escalier vers +z)
    reindeer(E, 11.f, -7.2f, 0, 1);
    add(E, Kind::Wall, 10.f, 14.f, 3.8f, 4.2f, 0.f, 3.f);
    chimney(E, { 12.5f, 5.2f, 1.5f }, { 1.5f, 2.f, 1.5f });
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

    chimney(E, { -12.f, 1.f, -6.f }, { 1.5f, 2.f, 1.5f });    // C1 : rive de depart
    chimney(E, { 1.5f, 1.2f, -1.5f }, { 1.5f, 2.f, 1.5f });   // C2 : flottante, a portee de saut depuis le bord
    // C3 : flottante en hauteur, en sautant du haut de l'escalier de rennes
    reindeer(E, -4.8f, -5.f, 1, 0);
    chimney(E, { 5.f, 5.5f, -5.f }, { 1.5f, 2.f, 1.5f });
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
    chimney(E, { 10.f, 1.f, 0.f }, { 1.5f, 2.f, 1.5f });

    // C2 : pilier de 6 m au bord du gouffre -> tomber, revenir par le haut, se poser dessus
    add(E, Kind::Wall, 4.f, 6.f, 0, 6.f, -2.f, 2.f);
    chimney(E, { 5.3f, 7.f, 1.2f }, { 1.2f, 2.f, 1.2f });

    // C3 : compartiment sud ferme par des baies indestructibles et le plafond
    // -> noclip a travers le mur nord, on reapparait au sud
    add(E, Kind::Floor, -8.25f, -7.75f, 0, h, -hz, -5.f);
    add(E, Kind::Floor, -4.25f, -3.75f, 0, h, -hz, -5.f);
    add(E, Kind::Floor, -8.25f, -3.75f, 0, h, -5.25f, -4.75f);
    chimney(E, { -6.f, 1.f, -6.8f }, { 1.5f, 2.f, 1.5f });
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
    floorRect(E, -hx, hx, -hz, hz);
    ceilingRect(E, h, -hx, hx, -hz, hz);
    add(E, Kind::Wall, -hx - kThick, -hx, 0, h, -hz, hz);
    add(E, Kind::Wall, -hx, 1.75f, 0, h, -hz - kThick, -hz);
    add(E, Kind::Wall, -hx, 1.75f, 0, h, hz, hz + kThick);
    add(E, Kind::Floor, hx, hx + kThick, 0, h, -hz, hz);
    add(E, Kind::Floor, 1.75f, hx, 0, h, -hz - kThick, -hz);
    add(E, Kind::Floor, 1.75f, hx, 0, h, hz, hz + kThick);

    // Cloison indestructible jusqu'au plafond, avec un conduit au ras du sol (0,5 m)
    add(E, Kind::Floor, 1.75f, 2.25f, 0, h, -hz, -1);
    add(E, Kind::Floor, 1.75f, 2.25f, 0, h, 1, hz);
    add(E, Kind::Floor, 1.75f, 2.25f, 0.5f, h, -1, 1);
    chimney(E, { 8.f, 1.f, 4.f }, { 1.5f, 2.f, 1.5f });              // C1 : derriere la cloison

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
    chimney(E, { -8.f, 1.f, 4.5f }, { 1.2f, 2.f, 1.2f });

    // C3 : coin ferme par des baies qui s'arretent a 7,5 m -> miniature et gravite inversee
    add(E, Kind::Floor, 6.f, hx, 0, 7.5f, -3.25f, -2.75f);
    add(E, Kind::Floor, 5.75f, 6.25f, 0, 7.5f, -hz, -3.f);
    chimney(E, { 10.f, 1.f, -6.f }, { 1.5f, 2.f, 1.5f });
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
    chimney(E, { 1.f, 1.f, -5.5f }, { 1.2f, 2.f, 1.2f });

    // C2 : plateforme mobile vers l'ile, balayee par un laser du sol au plafond
    mover(E, Kind::Floor, 4.f, 6.f, -0.5f, 0.f, -1.f, 1.f, { 4.f, 0, 0 }, 4.f);
    mover(E, Kind::Hazard, 10.f, 14.f, 0.f, h, -8.f, -7.7f, { 0, 0, 15.7f }, 3.f);
    chimney(E, { 12.5f, 1.f, 0.f }, { 1.5f, 2.f, 1.5f });

    // C3 : corniche a 6 m, desservie par un ascenseur rapide
    add(E, Kind::Floor, -14.f, -9.f, 0, 6.f, 6.f, 8.f);
    mover(E, Kind::Floor, -9.f, -7.f, -0.5f, 0.f, 6.f, 8.f, { 0, 6.f, 0 }, 3.f);
    chimney(E, { -11.5f, 7.f, 7.f }, { 1.2f, 2.f, 1.2f });
}

const LevelInfo kLevels[] = {
    { "Premier jour au service colis",
      "Ramasse les cadeaux et livre-les dans les cheminees.", 60.f, 0, 6.f },
    { "Le premier plantage",
      "Touche 1 : la gravite s'inverse. Le plafond devient le sol.", 75.f, 1, 8.f },
    { "Fuite de memoire",
      "Touche 2 : les murs se traversent. Pas les baies serveur, ni le sol.", 90.f, 2, 8.f },
    { "Rennes en double",
      "Touche 3 : les rennes se dupliquent en escalier. Attention au vide.", 110.f, 3, 9.f },
    { "Ecran noir",
      "Touche 4 : sans textures, les chemins invisibles apparaissent.", 150.f, 4, 9.f },
    { "Desynchronisation",
      "Touche 5 : retour 3 s en arriere, en gardant ton cadeau.", 130.f, 5, 9.f },
    { "Hors limites",
      "Touche 6 : le monde boucle. Sors d'un cote, reviens de l'autre.", 140.f, 6, 9.f },
    { "Mise a l'echelle",
      "Touche 7 : lutin miniature. Il passe partout, mais saute moins haut.", 150.f, 7, 8.f },
    { "Interblocage",
      "Touche 8 : fige tout ce qui bouge. Les pieges aussi.", 170.f, 8, 9.f },
};
void (*const kBuilders[])(World&) = { level0, level1, level2, level3, level4, level5, level6, level7, level8 };
}

int levelCount() { return (int)(sizeof(kLevels) / sizeof(kLevels[0])); }
const LevelInfo& levelInfo(int index) { return kLevels[index]; }

void buildLevel(World& w, int index)
{
    current = index;
    moverTime = 0.f;
    kBuilders[index](w);
    w.boundsMin = roomMin;
    w.boundsMax = roomMax;
    w.player = Entity{};
    w.player.pos = spawn;
    w.player.size = { 0.6f, 1.2f, 0.6f };
    w.carryingGift = false;
    w.timeLeft = kLevels[index].time;
}

void respawnPlayer(World& w)
{
    w.player.pos = spawn;
    w.player.vel = {};
    if (w.carryingGift) {
        w.carryingGift = false;
        spawnGiftAtPile(w);
    }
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

namespace {
Color colorOf(Kind k)
{
    switch (k) {
    case Kind::Floor:    return { 70, 60, 75, 255 };    // indestructible : gris violace
    case Kind::Wall:     return { 150, 120, 90, 255 };
    case Kind::Gift:     return { 40, 200, 90, 255 };
    case Kind::Chimney:  return { 170, 60, 45, 255 };
    case Kind::Reindeer: return { 140, 90, 50, 255 };
    case Kind::Hazard:   return { 255, 60, 30, 255 };
    }
    return MAGENTA;
}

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
    float dx = e.vel.x, dz = e.vel.z;
    if (dx == 0 && dz == 0) dx = 1;
    float half = std::fabs(dx) * e.size.x / 2 + std::fabs(dz) * e.size.z / 2;
    Vector3 head = { p.x + dx * half, p.y + e.size.y * 0.6f, p.z + dz * half };
    DrawCube(head, 0.5f, 0.5f, 0.5f, c);
    DrawSphere({ head.x + dx * 0.28f, head.y, head.z + dz * 0.28f }, 0.1f, RED);   // nez
    DrawCube({ head.x - dz * 0.2f, head.y + 0.4f, head.z - dx * 0.2f }, 0.06f, 0.4f, 0.06f, BEIGE);   // bois
    DrawCube({ head.x + dz * 0.2f, head.y + 0.4f, head.z + dx * 0.2f }, 0.06f, 0.4f, 0.06f, BEIGE);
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
            DrawCubeWires(p, e.size.x, e.size.y, e.size.z, e.kind == Kind::Floor ? VIOLET : LIME);
            continue;
        }
        if (!e.visible) continue;
        if (e.kind == Kind::Chimney) {
            // Brique + ouverture cote piece : noire a livrer, verte une fois livree
            Color body = e.used ? Color{ 110, 90, 80, 255 } : c;
            DrawCube(p, e.size.x, e.size.y, e.size.z, body);
            DrawCubeWires(p, e.size.x, e.size.y, e.size.z, { 90, 30, 20, 255 });
            float side = isCeilingMounted(e) ? -1.f : 1.f;
            DrawCube({ p.x, p.y + side * (e.size.y / 2), p.z }, e.size.x * 0.6f, 0.05f, e.size.z * 0.6f,
                     e.used ? GREEN : BLACK);
            continue;
        }
        if (e.kind == Kind::Reindeer) { drawReindeer(p, e, c); continue; }
        if (e.kind == Kind::Hazard) {
            // Piege : rouge vif qui pulse (fige = gris bleute)
            float pulse = w.frozen ? 0.f : 0.5f + 0.5f * std::sin((float)GetTime() * 10.f);
            Color hc = w.frozen ? Color{ 120, 140, 200, 230 } : ColorAlpha(c, 0.75f + 0.25f * pulse);
            DrawCube(p, e.size.x, e.size.y, e.size.z, hc);
            DrawCubeWires(p, e.size.x, e.size.y, e.size.z, w.frozen ? SKYBLUE : YELLOW);
            continue;
        }
        DrawCube(p, e.size.x, e.size.y, e.size.z, c);
        DrawCubeWires(p, e.size.x, e.size.y, e.size.z, ColorBrightness(c, -0.4f));
    }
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

void updateMovers(World& w, float dt)
{
    if (w.frozen) return;   // THREAD_DEADLOCK
    moverTime += dt;
    for (Entity& e : w.entities) {
        if (e.period <= 0.f) continue;
        float t = 0.5f - 0.5f * std::cos(2.f * PI * (moverTime / e.period + e.phase));
        Vec3 next = { e.origin.x + e.travel.x * t, e.origin.y + e.travel.y * t, e.origin.z + e.travel.z * t };
        Vec3 d = { next.x - e.pos.x, next.y - e.pos.y, next.z - e.pos.z };
        bool carry = e.solid && standsOn(w, e);
        e.pos = next;
        if (carry) {
            // Plateforme : emporte le lutin pose dessus
            w.player.pos.x += d.x; w.player.pos.y += d.y; w.player.pos.z += d.z;
        } else if (e.solid && overlapBox(w.player, e)) {
            // Bloc qui pousse le lutin sur le cote : on le sort par l'axe le plus court
            Entity& p = w.player;
            float px = (p.size.x + e.size.x) / 2 - std::fabs(p.pos.x - e.pos.x);
            float pz = (p.size.z + e.size.z) / 2 - std::fabs(p.pos.z - e.pos.z);
            if (px < pz) p.pos.x += (p.pos.x < e.pos.x ? -px : px);
            else p.pos.z += (p.pos.z < e.pos.z ? -pz : pz);
        }
    }
}

bool touchesHazard(const World& w)
{
    for (const Entity& e : w.entities)
        if (e.kind == Kind::Hazard && overlapBox(w.player, e, 0.1f)) return true;
    return false;
}
