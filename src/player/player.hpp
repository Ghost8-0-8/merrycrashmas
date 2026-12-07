#pragma once
#include "core/contract.hpp"

constexpr float kStabilityPerGift = 0.2f;   // 5 cadeaux livres = stabilite 100 % = boss

// Deplacement, saut, gravite, collisions et interaction (E) du lutin.
// camYaw : orientation de la camera (radians), les deplacements lui sont relatifs.
// mirrored : vrai quand la camera est retournee (gravite inversee), inverse gauche/droite.
void updatePlayer(World& world, float dt, float camYaw, bool mirrored);
// Dessine le lutin (appele dans BeginMode3D).
void drawPlayer(const World& world);
// Pour les invites a l'ecran : une action E est possible maintenant
bool canPickup(const World& world);
bool canDeliver(const World& world);
