#pragma once

// Ecarts entre systemes (Windows, Linux) que raylib couvre mal.

// Ouvre une adresse dans le navigateur sans bloquer le jeu. Sous Linux, OpenURL de raylib attend la fin
// de xdg-open : sans environnement de bureau (i3, sway...), xdg-open garde le navigateur au premier plan
// et le jeu gelerait jusqu'a sa fermeture.
void openLink(const char* url);
