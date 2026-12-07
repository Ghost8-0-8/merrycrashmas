#pragma once
#include "core/contract.hpp"

// Construit l'atelier du Pere Noel et place le lutin au depart.
void buildWorkshop(World& world);
// Remet les cadeaux initiaux si plus aucun cadeau n'existe (ni au sol, ni porte).
void respawnGiftsIfNone(World& world);
// Dessine toutes les entites (appele dans BeginMode3D).
void drawLevel(const World& world);
