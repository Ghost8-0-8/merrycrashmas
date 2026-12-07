#pragma once
#include "core/contract.hpp"
#include "raylib.h"

// Un niveau = une piece de l'usine. Le niveau i donne acces aux i premiers bugs
// de makeGlitches() ; le terminer debloque le bug suivant.
struct LevelInfo {
    const char* name;     // titre affiche
    const char* intro;    // consigne affichee au debut du niveau
    float time;           // secondes avant le crash
    int bugs;             // nombre de bugs utilisables (dans l'ordre de makeGlitches)
    float height;         // hauteur sous plafond
};

int levelCount();
const LevelInfo& levelInfo(int index);
// Premier niveau du mode histoire : avant, le tutoriel (un bug de plus par niveau) ; ensuite, les 8 bugs combines
int firstStoryLevel();

// Construit le niveau et place le lutin au depart.
void buildLevel(World& world, int index);
// Orientation de depart de la camera (radians) pour le niveau construit : le niveau 0 commence
// dehors, face a l'atelier.
float spawnYaw();
// Neige du village (niveau 0) : le lutin y est-il pose ? Empreinte de botte a `feet`,
// orientee selon `facing` (radians, 0 = +z), pied gauche (side = 0) ou droit (1).
bool isOnSnow(const World& world);
void addFootprint(Vec3 feet, float facing, int side);
// Chute dans un trou ou hors du monde : retour au depart, le cadeau porte retourne sur la pile.
void respawnPlayer(World& world);
// Vrai si le lutin est sorti du niveau (tombe dans un trou, aspire par un trou du plafond...).
bool isOutOfLevel(const World& world);
// Fait reapparaitre un cadeau sur la pile de depart (apres chaque livraison).
void spawnGiftAtPile(World& world);

int chimneyCount(const World& world);
int chimneysDelivered(const World& world);
// Cheminee accrochee au plafond (ouverture et fleche vers le bas) ?
bool isCeilingMounted(const Entity& chimney);

// Fait avancer les objets mobiles (sauf si World::frozen) et emporte le lutin pose dessus.
// Renvoie true si le lutin est ecrase (pousse contre un solide sans aucune place libre).
bool updateMovers(World& world, float dt);
// Le lutin touche-t-il un piege ?
bool touchesHazard(const World& world);

// Planches de sprites du niveau : a charger apres InitWindow, a liberer avant CloseWindow.
void loadLevel();
void unloadLevel();
// Dessine toutes les entites (appele dans BeginMode3D). Cadeaux, cheminees et decor sont des sprites.
void drawLevel(const World& world, const Camera3D& camera);
// Dessine le cadeau numero `variant` (Entity::model d'un cadeau), pose sur `bottom`.
// up : { 0, -1, 0 } pour un cadeau porte la tete en bas (gravite inversee).
void drawGift(const Camera3D& camera, int variant, Vector3 bottom, Vector3 up = { 0.f, 1.f, 0.f });
