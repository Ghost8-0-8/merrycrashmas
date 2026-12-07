#pragma once
#include "raylib.h"

// Gros glitch plein ecran, pour la transition vers le niveau suivant : l'image tremble,
// se decoupe en bandes et en blocs, les couleurs se separent, des bandes s'etirent,
// une mire TV clignote au pic. S'applique a tout l'ecran (scene, HUD et menus).
//
// Utilisation : startScreenGlitch(), puis a chaque frame updateScreenGlitch(dt) ;
// tant que screenGlitchActive(), encadrer tout le dessin de la frame (entre BeginDrawing
// et EndDrawing) par beginScreenGlitch() / endScreenGlitch().

void loadScreenGlitch();     // apres InitWindow
void unloadScreenGlitch();   // avant CloseWindow

void startScreenGlitch(float duration);
void updateScreenGlitch(float dt);
bool screenGlitchActive();
// Vrai une seule fois, au pic de l'effet : le bon moment pour changer de niveau sans que ca se voie
bool screenGlitchPeakReached();

void beginScreenGlitch();    // redirige le dessin de la frame vers une texture
void endScreenGlitch();      // dessine cette texture a l'ecran, deformee
