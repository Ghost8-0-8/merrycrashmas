#pragma once
#include "core/contract.hpp"

// Construit l'atelier du Pere Noel et place le lutin au depart.
void buildWorkshop(World& world);
// Fait reapparaitre un cadeau sur la pile de depart (apres chaque livraison).
void spawnGiftAtPile(World& world);
// Dessine toutes les entites (appele dans BeginMode3D).
void drawLevel(const World& world);
