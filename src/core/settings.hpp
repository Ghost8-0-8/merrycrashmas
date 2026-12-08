#pragma once

// Parametres du joueur, sauvegardes dans settings.cfg (a cote du jeu).
// Lus par tous les modules : la Tache 3 applique musicVolume / sfxVolume a ses sons.
struct Settings {
    // Camera
    float mouseSensitivity = 1.f;   // multiplicateur, 0,2 a 3
    bool invertY = false;
    float fov = 60.f;               // degres, 45 a 100
    // Son (0 a 1)
    float masterVolume = 1.f;       // applique par le moteur (SetMasterVolume)
    float musicVolume = 0.7f;       // a appliquer par l'UI sur la musique
    float sfxVolume = 1.f;          // a appliquer par l'UI sur les effets
    // Affichage
    bool fullscreen = false;        // plein ecran fenetre sans bordure
    bool showFps = false;
    float shakeIntensity = 1.f;     // secousses de camera, 0 a 1
    bool screenFlashes = true;      // flashs, bandes de glitch, ecran qui gresille (photosensibilite)
    bool lighting = true;           // eclairage du monde (lumieres, brouillard) ; coupe : rendu plat, plus leger
    bool showGhost = true;          // fantome du record : la meilleure partie rejouee en meme temps (core/ghost.hpp)
    // Progression
    int maxLevelReached = 0;        // dernier niveau atteint (menu Continuer / Choisir un niveau)
    // Records par niveau (lignes best<i> et stars<i> de settings.cfg)
    static constexpr int kMaxSavedLevels = 16;
    float bestTime[kMaxSavedLevels] = {};   // meilleur temps (s), 0 = jamais termine
    int stars[kMaxSavedLevels] = {};        // meilleur nombre d'etoiles, 0 a 3
    bool bonus[kMaxSavedLevels] = {};       // fichier corrompu trouve (ligne bonus<i>, level/bonus.hpp)
};

Settings& settings();
void loadSettings();    // au demarrage, apres InitWindow ; valeurs par defaut si le fichier manque
void saveSettings();
// Mode capture (outil de dev) : saveSettings() n'ecrit plus rien, la sauvegarde du joueur reste intacte
void setSettingsReadOnly(bool readOnly);
bool settingsReadOnly();   // vrai en mode capture : les autres sauvegardes (fantomes) ne s'ecrivent pas non plus
void applySettings();   // volume general, plein ecran et eclairage
