#pragma once
#include "core/contract.hpp"
#include "raylib.h"


// Deplacement, saut, gravite, collisions et interaction (E) du lutin.
// camYaw : orientation de la camera (radians), les deplacements lui sont relatifs.
// mirrored : vrai quand la camera est retournee (gravite inversee), inverse gauche/droite.
void updatePlayer(World& world, float dt, float camYaw, bool mirrored);
// Planches de sprites du lutin : a charger apres InitWindow, a liberer avant CloseWindow.
void loadPlayer();
void unloadPlayer();
// Dessine le lutin (appele dans BeginMode3D), face a la camera.
void drawPlayer(const World& world, const Camera3D& camera);
// Le lutin est-il dans un solide (ex. clipping coupe au milieu d'un mur) ?
bool playerStuck(const World& world);
// Sort le lutin d'un solide dans lequel il se retrouve (copie de renne, retour en arriere, monde qui boucle) :
// d'abord par la face la plus proche (on prefere remonter dessus), sinon position libre la plus proche (3 m max).
// Renvoie false s'il n'y a aucune place libre : le lutin n'est pas deplace.
bool unstickPlayer(World& world);
// Oublie l'etat du saut (au sol, coyote time, appui memorise) : a appeler apres une teleportation
// (nouveau niveau, retour au depart, retour en arriere).
void resetPlayerMotion();
// Pour les invites a l'ecran : une action E est possible maintenant
bool canPickup(const World& world);
bool canDeliver(const World& world);
