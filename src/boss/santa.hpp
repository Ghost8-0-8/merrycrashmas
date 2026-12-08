#pragma once
#include "raylib.h"

// Pere Noel en sprites (assets/perenoel.png et sa version corrompue assets/perenoelcorro.png).
// Utilise par le PNJ du village (niveau 0) et par le boss de fin (SANTA.EXE).

enum SantaSheet { SANTA_NORMAL, SANTA_CORRUPT, SANTA_SHEET_COUNT };

// Lignes des planches
// Normal  : 0 face (repos, rire, salut) | 1 marche (profil droit) | 2 course | 3 joie, saut
//           4 tend un cadeau (cols 0-2), de dos (cols 4-7) | 5 KO, etoiles, se releve, salue (6 frames)
// Corrompu: 0 face | 1 marche | 2 course | 3 bras leve -> pixels | 4 a terre -> dissous (6 frames)
// Dans chaque ligne de la planche corrompue, la corruption augmente de gauche a droite.

void loadSanta();     // apres InitWindow (appele par loadNpcs)
void unloadSanta();   // avant CloseWindow (appele par unloadNpcs)

int santaFrames(SantaSheet sheet, int row);   // nombre d'images de la ligne (0 si planche absente)

// Dans BeginMode3D. feet : bas-centre ; height : taille en metres du Pere Noel debout (l'echelle est
// la meme pour toutes les images, un Pere Noel couche est donc moins haut) ; flip : regarde vers la
// gauche de l'ecran (les profils de la planche regardent a droite).
void drawSanta(const Camera3D& camera, SantaSheet sheet, int col, int row, Vector3 feet, float height,
               bool flip = false, Color tint = WHITE);

// En 2D : la partie haute de l'image (keep = part gardee depuis le haut, 0.6 = buste) dans dest,
// proportions gardees, centree en bas.
void drawSanta2D(SantaSheet sheet, int col, int row, Rectangle dest, float keep = 0.6f, Color tint = WHITE);
// Dans BeginMode3D, fixe dans le monde (ecran geant) : right = droite de l'image, haut = +y
void drawSantaFixed(SantaSheet sheet, int col, int row, Vector3 feet, float height, Vector3 right,
                    Color tint = WHITE);
