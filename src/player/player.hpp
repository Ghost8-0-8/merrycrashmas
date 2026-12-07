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

// Commandes du lutin, lues une fois par image (la physique peut avancer en plusieurs pas)
struct PlayerInput {
    float fwd = 0.f, side = 0.f;   // -1 a 1
    bool jumpPressed = false;      // Espace vient d'etre appuye
    bool jumpDown = false;         // Espace tenu
    bool interact = false;         // E vient d'etre appuye
    float camYaw = 0.f;            // orientation de la camera (radians), les deplacements lui sont relatifs
    bool mirrored = false;         // camera retournee (gravite inversee) : gauche/droite inverses
};
PlayerInput readPlayerInput(float camYaw, bool mirrored);

// Deplacement, saut, gravite, collisions et interaction (E) du lutin, pour un pas de dt secondes.
PlayerEvents updatePlayer(World& world, float dt, const PlayerInput& input);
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
