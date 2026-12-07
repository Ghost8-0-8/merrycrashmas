#pragma once
#include "core/contract.hpp"
#include "raylib.h"

// Construit l'atelier du Pere Noel et place le lutin au depart.
void buildWorkshop(World& world);
// Fait reapparaitre un cadeau sur la pile de depart (apres chaque livraison).
void spawnGiftAtPile(World& world);
// Planche des cadeaux : a charger apres InitWindow, a liberer avant CloseWindow.
void loadLevel();
void unloadLevel();
// Dessine toutes les entites (appele dans BeginMode3D). Les cadeaux sont des sprites face a la camera.
void drawLevel(const World& world, const Camera3D& camera);
// Dessine le cadeau numero `variant` (Entity::model d'un cadeau), pose sur `bottom`.
// up : { 0, -1, 0 } pour un cadeau porte la tete en bas (gravite inversee).
void drawGift(const Camera3D& camera, int variant, Vector3 bottom, Vector3 up = { 0.f, 1.f, 0.f });
