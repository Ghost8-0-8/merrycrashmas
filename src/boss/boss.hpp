#pragma once
#include "core/contract.hpp"
#include "raylib.h"

// Boss de fin : SANTA.EXE, la copie corrompue du Pere Noel par le serveur central.
// Il poursuit le lutin dans la salle du serveur ; le lutin ramasse des patchs (cadeaux lumineux)
// et le touche avec : trois patchs et il se dissout, le vrai Pere Noel se reveille.
void bossStart(World&);
void bossUpdate(World&, float dt);
void bossDraw3D(const World&, const Camera3D&);   // dans BeginMode3D
void bossDraw(const World&);                      // 2D, apres EndMode3D
bool bossDone();
// Finale : le Pere Noel dans l'ecran bleu geant, de plus en plus corrompu (0 propre -> 1 SANTA.EXE).
// Dans BeginMode3D, avant le combat.
void bossScreenDraw(const Camera3D&, float corruption);
