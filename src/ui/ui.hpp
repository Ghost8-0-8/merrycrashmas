#pragma once
#include "core/contract.hpp"

bool loadAssets();
void unloadAssets();
void drawHUD(const World&);
void playSfx(int id);
// Voix robot "bug ajoute" : a jouer quand l'ecran de niveau termine s'affiche (volume des effets)
void playLevelUp();
// Voix robot (assets/sfx/robot/), volume des effets, la musique baisse pendant qu'elles parlent
enum Voice {
    VOICE_LAST_LEVEL,      // lastlevel.ogg : ecran de fin du niveau 8, avant la finale
    VOICE_MERRY_CORRUPT,   // merrychristmasCorro.ogg : "Ho, ho, ho. Joie, joie, joyeux Noel" de SANTA.EXE
    VOICE_REBOOT,          // redemarrage.ogg : "Redemarrage termine", debut du boss
    VOICE_COUNT
};
void playVoice(int voice);
// Retour en arriere (touche 5) : la musique en cours recule de `seconds`, facon cassette rembobinee
// (petits bouts aigus qui reculent), puis repart en reprenant sa vitesse
void musicRewind(float seconds);
// Clic sur un bouton de menu (meme son que le ramassage d'un cadeau : collectgift.ogg)
void playMenuClick();
// Survol d'un bouton de menu : meme son, plus aigu et plus doux
void playMenuHover();
// Porte d'entree : ouverture (declic + grincement), fermeture (grincement), claquement quand
// elle se referme. Sons generes, remplaces par assets/sfx/door_open.ogg / door_close.ogg s'ils existent.
enum DoorSound { DOOR_SFX_OPEN, DOOR_SFX_CLOSE, DOOR_SFX_SHUT, DOOR_SFX_COUNT };
void playDoorSfx(int sound);
// Un pas du lutin (assets/sfx/footstep.ogg, decoupe en pas separes) : un pas au hasard,
// hauteur legerement variee. volume : 0 a 1 (atterrissage plus fort qu'un pas de course).
void playFootstep(float volume = 1.f);
// Pas dans la neige : crissement genere (plusieurs variantes, hauteur variee)
void playSnowStep(float volume = 1.f);
// Sons de glitch (assets/sfx/glitch1..5.wav), joues par les glitchs. pitch : 1 = normal,
// < 1 plus grave et plus long, > 1 plus aigu. Plusieurs sons peuvent se superposer.
enum GlitchSound {
    GLITCH_SFX_1, GLITCH_SFX_2, GLITCH_SFX_3, GLITCH_SFX_4, GLITCH_SFX_5,
    GLITCH_SFX_TELEPORT,   // ekkoult.ogg : teleportation du retour en arriere
    GLITCH_SFX_COUNT
};
void playGlitchSfx(int sound, float pitch = 1.f);

// Musique de fond, en streaming. A appeler a chaque frame : fondu enchaine vers `track`,
// volume = settings().musicVolume (applique en direct).
// MUSIC_BOSS : finale (boss.ogg, avec des glitchs) ; MUSIC_SANTA_EXE : combat contre SANTA.EXE (epicboss.ogg)
// MUSIC_VICTORY : ecran de victoire (victory.ogg)
enum MusicTrack { MUSIC_NONE, MUSIC_MENU, MUSIC_GAME, MUSIC_BOSS, MUSIC_SANTA_EXE, MUSIC_VICTORY, MUSIC_COUNT };
void updateMusic(int track, float dt);
// Menu pause : la musique en cours s'arrete la ou elle en est, et reprend au meme endroit
void setMusicPaused(bool paused);
