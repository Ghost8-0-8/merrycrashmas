#pragma once
#include "core/contract.hpp"
#include "raylib.h"


// Ce qui s'est passe pendant la frame (pour les particules, le son, la camera)
struct PlayerEvents {
    bool jumped = false;
    bool landed = false;
    float impact = 0.f;      // vitesse de chute a l'atterrissage (m/s)
    bool footstep = false;   // un pas au sol (poussiere)
    bool picked = false;     // cadeau ramasse a giftPos
    Vec3 giftPos;
    bool delivered = false;  // cadeau livre dans la cheminee a chimneyPos
    Vec3 chimneyPos;
};

// Deplacement, saut, gravite, collisions et interaction (E) du lutin.
// camYaw : orientation de la camera (radians), les deplacements lui sont relatifs.
// mirrored : vrai quand la camera est retournee (gravite inversee), inverse gauche/droite.
PlayerEvents updatePlayer(World& world, float dt, float camYaw, bool mirrored);
// Remet a zero l'etat du lutin (saut en cours, ecrasement...) : debut de niveau, reapparition.
void resetPlayerMotion();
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
