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
// Pour les invites a l'ecran : une action E est possible maintenant
bool canPickup(const World& world);
bool canDeliver(const World& world);
// Sort le lutin d'un solide dans lequel il se retrouve (fin de noclip, lutin qui regrandit...).
void unstickPlayer(World& world);
