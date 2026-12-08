#pragma once
#include "core/contract.hpp"
#include "raylib.h"

// Fichiers corrompus : un objet bonus cache par niveau (niveaux 1 a 13), atteignable seulement en se
// servant intelligemment d'un bug. A part des cadeaux et des cheminees : pas d'entite, pas d'objectif,
// pas de marqueur hors champ. Ramasse au contact. Un plantage (chute, piege, surchauffe) le fait
// retourner a sa place, comme le cadeau porte retourne sur la pile. Il ne compte qu'une fois le
// niveau termine (Game::finishRun, comme les etoiles) : ni apres F5, ni sauvegarde en mode jury.

bool hasBonus(int level);              // le niveau cache-t-il un fichier corrompu ?
int bonusLevelCount();                 // nombre de niveaux qui en cachent un
const char* bonusName(int level);      // "corrupt_03.dat"
Vec3 bonusPosition(int level);         // centre du fichier
void resetBonus(int level);            // debut du niveau (buildLevel) : le fichier est a sa place
bool updateBonus(const World& w);      // a chaque pas : vrai au pas ou le lutin le touche
bool bonusTaken();                     // ramasse pendant la partie en cours
void dropBonus();                      // plantage : le fichier retourne a sa place
// Fin de niveau (pas apres F5) : le fichier ramasse compte pour la session, et dans settings.cfg si
// persist. Vrai si settings() a change (a sauvegarder). bonusWasNew() : premier ramassage du niveau
bool bonusFinishRun(int level, bool persist);
bool bonusWasNew();
bool bonusFound(int level);            // sauvegarde ou trouve pendant la session
int bonusFoundCount();
// Dans BeginMode3D : fichier qui flotte, brille et glitche ; une lueur passe a travers les murs
void drawBonus(const World& w, const Camera3D& camera);
// Icone 2D (menus, HUD) : feuille au coin plie, pleine si trouve, en contour sinon
void drawBonusIcon(float x, float y, float h, bool found, float alpha = 1.f);
