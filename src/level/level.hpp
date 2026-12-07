#pragma once
#include "core/contract.hpp"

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

// Construit le niveau et place le lutin au depart.
void buildLevel(World& world, int index);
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
void updateMovers(World& world, float dt);
// Le lutin touche-t-il un piege ?
bool touchesHazard(const World& world);

// Dessine toutes les entites (appele dans BeginMode3D).
void drawLevel(const World& world);
