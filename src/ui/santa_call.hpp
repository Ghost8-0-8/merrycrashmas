#pragma once

// Appel du Pere Noel : au debut de chaque niveau, il apparait sur un ecran geant (visio depuis la salle
// des serveurs) et dit quelques repliques. Plus le serveur plante (niveaux suivants), plus l'image et
// le texte glitchent, jusqu'a ce que SANTA.EXE prenne sa place dans la finale.

// Lance l'appel du niveau `level` (sur `levelCount`), apres `delay` secondes. Sans replique : rien.
void santaCallStart(int level, int levelCount, float delay = 1.2f);
void santaCallStop();
// A chaque image de jeu (pas en pause). skip : ligne suivante (Entree ou Tab)
void santaCallUpdate(float dt, bool skip);
// En 2D, avec le HUD du jeu
void santaCallDraw();
bool santaCallActive();
