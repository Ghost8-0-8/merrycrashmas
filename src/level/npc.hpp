#pragma once
#include "core/contract.hpp"
#include "raylib.h"
#include <vector>

// Lutins de l'atelier (PNJ) : decor anime pose dans les niveaux, sans collision (ce ne sont pas des
// Entity), qui regardent le lutin et parlent dans une bulle quand il approche. Places par les
// fonctions de niveau (level.cpp), une ligne par PNJ ; les repliques sont dans npc.cpp.

// Couleur du bonnet (le rouge du sprite est change au chargement)
enum NpcHat { HAT_RED, HAT_BLUE, HAT_PURPLE, HAT_GOLD, HAT_GREEN, HAT_COUNT };

// Jeu de repliques d'un PNJ (nom et phrases, dans npc.cpp)
enum NpcTalk {
    TALK_VILLAGE, TALK_SNOWMAN, TALK_GRAVITY, TALK_CLIP, TALK_REINDEER, TALK_TEXTURES, TALK_ROLLBACK,
    TALK_WRAP, TALK_SCALE, TALK_FREEZE, TALK_STORY1, TALK_STORY2, TALK_STORY3, TALK_STORY4,
    TALK_FINALE, TALK_SCREEN, TALK_SANTA, TALK_BOSS, TALK_BOSS_SCREEN, TALK_COUNT
};

struct Npc {
    Vec3 feet;              // bas-centre, pose sur le sol
    NpcTalk talk;
    NpcHat hat;
    float height;           // m (le lutin du joueur fait 1,2 m)
    float facing = 0.f;     // radians, 0 = +z (vers le lutin)
    int shownDir = 0;       // planche affichee (marge anti-clignotement)
    float clock = 0.f;      // animation d'attente (s'arrete si World::frozen)
    float bubble = 0.f;     // 0 -> 1 : fondu de la bulle
    bool talking = false;   // le lutin est assez pres (hysteresis)
    int line = -1;          // replique affichee
    float lineTime = 0.f;   // depuis le debut de la replique
    float hop = 0.f;        // petit saut quand il commence a parler (s restantes)
    bool santa = false;     // le Pere Noel (planche boss/santa), pas un lutin
};

// Vide la liste (debut de buildLevel) et ajoute un PNJ (fonctions de niveau)
void clearNpcs();
void addNpc(Vec3 feet, NpcTalk talk, NpcHat hat, float height = 1.f);
// Le Pere Noel (village du niveau 0) : meme comportement, planche du Pere Noel
void addSanta(Vec3 feet, NpcTalk talk, float height = 1.9f);
const std::vector<Npc>& npcs();
// Change les repliques des PNJ qui disent `from` (ex. combat contre SANTA.EXE : astuces du boss)
void setNpcTalk(NpcTalk from, NpcTalk to);

// Planches des PNJ (bonnets recolores) : appele par loadLevel / unloadLevel
void loadNpcs();
void unloadNpcs();
// Animation, regard et bulle ; a chaque pas de physique (appele par updateMovers)
void updateNpcs(const World& world, float dt);
// Dans BeginMode3D (drawLevel). hidden(feet) : PNJ a ne pas dessiner (vue en coupe)
void drawNpcs(const World& world, const Camera3D& camera, bool (*hidden)(Vector3));
// Bulles en 2D, apres EndMode3D. avoid : zones du HUD a ne pas recouvrir (bulle estompee dessus)
void drawNpcBubbles(const World& world, const Camera3D& camera, const std::vector<Rectangle>& avoid);
