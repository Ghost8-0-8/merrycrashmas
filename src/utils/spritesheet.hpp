#pragma once
#include "raylib.h"
#include <vector>

// Planche de sprites, decoupee puis recopiee dans un atlas avec une marge transparente
// autour de chaque frame : pas de morceau de sprite voisin, meme en petit avec les mipmaps.
// Frames rangees en cols x rows, index ligne * cols + colonne.
struct SpriteSheet {
    Texture2D texture{};                 // atlas reconstruit
    int cols = 1, rows = 1;
    std::vector<Rectangle> frames;       // rectangle de chaque frame dans l'atlas
    // Hauteur en pixels qui correspond au parametre `height` des fonctions de dessin, par frame.
    // Grille : celle du sprite au repos (ligne 0) pour toutes les frames, donc meme echelle partout.
    // Atlas : celle de la frame elle-meme.
    std::vector<float> refHeights;
    bool ok = false;                     // false : fichier introuvable, damier magenta de repli
};

// Planche en grille : une ligne = une animation, une colonne = une frame.
// Les frames sont trouvees grace aux bandes transparentes qui les separent (les planches
// generees ne sont pas des grilles regulieres). Hauteur d'une frame = hauteur de sa ligne,
// bas de la frame = sol de la ligne. Si la detection echoue : grille reguliere + warning.
// alphaCut : les pixels d'alpha <= alphaCut deviennent transparents (poussieres, halos).
// area : partie de l'image a decouper ({} = toute l'image).
SpriteSheet loadSpriteSheet(const char* path, int cols, int rows, float alphaCut = 0.5f,
                            Rectangle area = {});
// Detourage d'un fond sombre reste opaque (halo cuit dans l'image) : en partant du bord de
// chaque zone, on retire les pixels sombres non verts et la lueur orangee qui les prolonge.
// Le feuillage, les decorations et les objets clairs arretent le remplissage.
struct BackdropKey {
    int darkMax = 80;           // fond = canal le plus fort sous ce seuil...
    float greenRatio = 1.15f;   // ...sauf si vert > rouge * greenRatio (feuillage dans l'ombre)
    float keepBottom = 0.12f;   // bas de la zone laisse intact (tronc, socle : l'alpha suffit)
};

// Planche libre (decors de tailles differentes, etiquettes a ignorer...) : une zone
// approximative par sprite, resserree automatiquement sur son contenu. Frames : (i, 0).
SpriteSheet loadSpriteAtlas(const char* path, const std::vector<Rectangle>& regions,
                            float alphaCut = 0.5f, const BackdropKey* backdrop = nullptr);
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

// Les deux fonctions suivantes s'appellent dans BeginMode3D. Les pixels transparents
// sont jetes (pas de rectangle invisible qui masque le decor), le sprite se voit des deux cotes.
// feet   : point du monde ou poser le bas-centre de la frame
// height : hauteur en metres de la reference (voir SpriteSheet::refHeights)
// up     : "haut" du sprite, { 0, -1, 0 } pour un objet tete en bas (plafond)

// Toujours face a la camera (personnages, objets)
void drawSpriteBillboard(const Camera3D& camera, const SpriteSheet& sheet, int col, int row,
                         Vector3 feet, float height, Vector3 up = { 0.f, 1.f, 0.f },
                         Color tint = WHITE);
// Fixe dans le monde (contre un mur...) : right = direction de la droite du sprite
void drawSpriteQuad(const SpriteSheet& sheet, int col, int row, Vector3 feet, float height,
                    Vector3 right, Vector3 up = { 0.f, 1.f, 0.f }, Color tint = WHITE);
