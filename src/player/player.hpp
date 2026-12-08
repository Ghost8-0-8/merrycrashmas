#pragma once
#include "core/contract.hpp"
#include "raylib.h"


// Ce qui s'est passe pendant la frame (pour les particules, le son, la camera)
struct PlayerEvents {
    bool jumped = false;
    bool landed = false;
    float impact = 0.f;      // vitesse de chute a l'atterrissage (m/s)
    bool footstep = false;   // un pas au sol (poussiere)
    bool skid = false;       // demi-tour en pleine course (poussiere de derapage vers skidDir)
    Vec3 skidDir;
    bool bonk = false;       // tete cognee contre un plafond (etincelles)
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
// Planches de sprites du lutin : a charger apres InitWindow, a liberer avant CloseWindow.
void loadPlayer();
void unloadPlayer();
// Dessine le lutin (appele dans BeginMode3D), face a la camera.
void drawPlayer(const World& world, const Camera3D& camera);
// Pose d'une silhouette ; par defaut : au repos face camera, a la taille et dans le sens du lutin
struct GhostPose {
    float up = 0.f;          // 1 a l'endroit, -1 a l'envers (gravite inversee) ; 0 : sens de la gravite actuelle
    float height = 0.f;      // taille (m) ; 0 : celle du lutin
    bool turned = false;     // tourne vers facing (planche choisie selon la camera) au lieu de faire face
    float facing = 0.f;      // radians, comme playerFacing()
    bool running = false;    // animation de course (si turned)
    bool airborne = false;   // pose de saut d'apres vy (si turned)
    float vy = 0.f;          // vitesse vers le haut du lutin (m/s)
    float clock = 0.f;       // temps des animations (s) (si turned)
};
// Silhouette du lutin placee en pos (centre), teintee : apercu d'un glitch (retour en arriere), fantome du record.
// A appeler dans BeginMode3D apres drawPlayer, en BLEND_ADDITIVE : l'alpha de tint dose la luminosite.
// Sans textures : boite en fil de fer.
void drawPlayerGhost(const World& world, Vec3 pos, Color tint, const GhostPose& pose = {});
// Le lutin est-il dans un solide (ex. clipping coupe au milieu d'un mur) ?
bool playerStuck(const World& world);
// Sort le lutin d'un solide dans lequel il se retrouve (copie de renne, retour en arriere, monde qui boucle) :
// d'abord par la face la plus proche (on prefere remonter dessus), sinon position libre la plus proche (3 m max).
// Renvoie false s'il n'y a aucune place libre : le lutin n'est pas deplace.
bool unstickPlayer(World& world);
// Oublie l'etat du saut (au sol, coyote time, appui memorise, ecrasement) : a appeler apres une
// teleportation (nouveau niveau, retour au depart, retour en arriere). Le lutin se rematerialise.
void resetPlayerMotion();
// Pour les invites a l'ecran : une action E est possible maintenant
bool canPickup(const World& world);
bool canDeliver(const World& world);
// Direction du lutin (radians, memes axes que PlayerInput::camYaw) : recentrer la camera derriere lui
float playerFacing();
// Tourne le lutin d'un coup vers yaw (memes axes) : debut de niveau, retour au depart apres un plantage.
// resetPlayerMotion() ne touche pas a la direction (retour en arriere : le lutin garde son cap).
void setPlayerFacing(float yaw);
bool playerGrounded();   // au sol (ou sur une plateforme) au dernier pas
