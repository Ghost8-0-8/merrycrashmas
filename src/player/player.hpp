#pragma once
#include "core/contract.hpp"

// Deplacement, saut, gravite, collisions et interaction (E) du lutin.
// camYaw : orientation de la camera (radians), les deplacements lui sont relatifs.
// mirrored : vrai quand la camera est retournee (gravite inversee), inverse gauche/droite.
void updatePlayer(World& world, float dt, float camYaw, bool mirrored);
// Dessine le lutin (appele dans BeginMode3D).
void drawPlayer(const World& world);
