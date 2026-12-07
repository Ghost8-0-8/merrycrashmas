#pragma once
#include "core/contract.hpp"
#include "core/menu.hpp"
#include "raylib.h"
#include <string>

enum class GameState {
    MainMenu, LevelSelect, Settings, Controls,   // menus (scene du niveau en fond)
    Playing, Paused, LevelComplete, Boss, Victory, Defeat,
};

class Game {
public:
    Game();
    ~Game();
    void update(float dt);
    void draw();
    bool shouldQuit() const { return quitRequested; }

private:
    // Progression
    void startLevel(int index);
    void play(int index);          // demarre un niveau et passe en jeu
    void resume();
    void stopAllGlitches();
    void nextLevel();              // niveau suivant, avec le gros glitch de transition
    void goToNextLevel();          // change vraiment de niveau (au pic du glitch)
    void toggleGlitch(size_t glitchIndex);
    void showBanner(const char* title, const char* text);   // bandeau court (chute, bug refuse)
    void updateHeat(float dt);     // surchauffe du serveur : le cout des bugs cumules

    // Retours visuels : secousse de camera, flash, parasites a l'ecran (reglages en haut de game.cpp)
    void feedback(float shake, float glitch, Color flash, float flashAlpha);
    void updateFx(float dt);
    float glitchAmount() const;    // intensite des parasites cette frame (evenements + surchauffe)
    void drawScene(const Camera3D& cam);
    void drawGlitchedScene(float amount);
    bool isActive(const Glitch* g) const;
    int bugsAvailable() const;
    void updatePlaying(float dt);
    void updateCamera(float dt);
    void orbitCamera(float dt);    // camera qui tourne lentement derriere les menus

    // Menus
    void openMenu(GameState s);
    void handleMenu(int id);
    void drawMenuScreen();
    void drawOverlay(Color bg);
    void drawLevelCompleteText(int y);
    void drawControlsText(int y);
    void drawGlitchPanel();
    void drawBanner();
    void drawPlayingHud(bool banner = true);

    World world;
    GameState state = GameState::MainMenu;
    GameState returnState = GameState::MainMenu;   // ou revenir depuis Parametres / Commandes / Niveaux
    Menu menu;
    int level = 0;
    bool debugAllBugs = false;   // F6 : tous les bugs disponibles
    bool quitRequested = false;
    bool nextLevelPending = false;   // transition en cours : le niveau change au pic du glitch

    std::vector<std::unique_ptr<Glitch>> glitches;
    std::vector<Glitch*> active;
    float heat = 0.f;   // 0 a 1 : charge du serveur, 1 = surchauffe (tous les bugs coupes, retour au depart)

    // Etat des retours visuels (tout decroit tout seul)
    float fxShake = 0.f;           // amplitude de la secousse (m)
    float fxGlitch = 0.f;          // parasites declenches par un evenement (0 a 1)
    float fxFlash = 0.f;           // opacite du flash plein ecran
    Color fxFlashColor = WHITE;
    float fxFov = 0.f;             // degres ajoutes au champ de vision (gravite qui s'inverse)
    float lastGravitySign = 1.f;
    int lastDelivered = 0;         // pour detecter une livraison
    RenderTexture2D sceneTarget{}; // scene 3D, decoupee en bandes quand il y a des parasites

    // Bandeau d'information (debut de niveau, chute...)
    std::string bannerTitle;
    std::string bannerText;
    float bannerTime = 0.f;

    Camera3D camera{};
    float camYaw = 0.f;
    float camPitch = 0.35f;
    float camUp = 1.f;   // 1 normal, -1 retourne (gravite inversee), interpole
};
