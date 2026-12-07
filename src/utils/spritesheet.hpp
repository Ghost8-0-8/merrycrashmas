#pragma once
#include "raylib.h"
#include <vector>

// Planche de sprites : cols x rows frames. Convention : une ligne = une animation,
// une colonne = une frame.
//
// Les frames sont detectees automatiquement grace aux bandes transparentes qui les
// separent (les planches generees ne sont pas des grilles regulieres), puis recopiees
// dans un atlas avec une marge transparente autour de chacune : pas de morceau de
// sprite voisin, meme en petit avec les mipmaps. Si la detection echoue sur une ligne,
// elle est decoupee en grille reguliere (avec un warning dans le log).
struct SpriteSheet {
    Texture2D texture{};                 // atlas reconstruit
    int cols = 1, rows = 1;
    // Rectangle de chaque frame dans l'atlas, index ligne * cols + colonne.
    // Largeur : celle du sprite. Hauteur : celle de toute sa ligne, bas de la frame = sol de la ligne.
    std::vector<Rectangle> frames;
    float refHeight = 1.f;               // hauteur en pixels du sprite au repos (ligne 0) : sert d'echelle
    bool ok = false;                     // false : fichier introuvable, damier magenta de repli
};

// Charge et decoupe une planche. Les pixels d'alpha <= alphaCut deviennent transparents
// (nettoie les poussieres autour des sprites). Ne plante jamais : repli magenta + log.
SpriteSheet loadSpriteSheet(const char* path, int cols, int rows, float alphaCut = 0.5f);
void unloadSpriteSheet(SpriteSheet& sheet);

// Rectangle source d'une frame dans sheet.texture (pour DrawTextureRec en 2D)
Rectangle spriteFrame(const SpriteSheet& sheet, int col, int row);

// Animation lue sur une ligne de la planche
struct SpriteAnim {
    int row = 0;
    int frames = 1;      // nombre de frames utilisees (a partir de la colonne 0)
    float fps = 10.f;
    bool loop = true;    // sinon reste bloquee sur la derniere frame
};
// Colonne a afficher apres `time` secondes d'animation
int spriteAnimFrame(const SpriteAnim& anim, float time);

// Dessine une frame en 3D, toujours face a la camera (a appeler dans BeginMode3D).
// feet   : point du monde ou poser le bas-centre de la frame (les pieds)
// height : taille du personnage au repos en metres, toutes les frames suivent la meme echelle
// up     : "haut" du sprite, { 0, -1, 0 } pour un personnage qui marche au plafond
// Les pixels transparents sont jetes (pas de rectangle invisible qui masque le decor).
void drawSpriteBillboard(const Camera3D& camera, const SpriteSheet& sheet, int col, int row,
                         Vector3 feet, float height, Vector3 up = { 0.f, 1.f, 0.f },
                         Color tint = WHITE);
