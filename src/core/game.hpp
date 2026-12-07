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
    void toggleGlitch(size_t glitchIndex);
    void showBanner(const char* title, const char* text);   // bandeau court (chute, bug refuse)
    void updateHeat(float dt);     // surchauffe du serveur : le cout des bugs cumules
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

    std::vector<std::unique_ptr<Glitch>> glitches;
    std::vector<Glitch*> active;
    float heat = 0.f;   // 0 a 1 : charge du serveur, 1 = surchauffe (tous les bugs coupes, retour au depart)

    // Bandeau d'information (debut de niveau, chute...)
    std::string bannerTitle;
    std::string bannerText;
    float bannerTime = 0.f;

    Camera3D camera{};
    float camYaw = 0.f;
    float camPitch = 0.35f;
    float camUp = 1.f;   // 1 normal, -1 retourne (gravite inversee), interpole
};
