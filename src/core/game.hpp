#pragma once
#include "core/contract.hpp"
#include "raylib.h"
#include <string>

enum class GameState { Title, Playing, LevelComplete, Boss, Victory, Defeat };

class Game {
public:
    Game();
    ~Game();
    void update(float dt);
    void draw();

private:
    void startLevel(int index);
    void stopAllGlitches();
    void toggleGlitch(size_t glitchIndex);
    bool isActive(const Glitch* g) const;
    int bugsAvailable() const;
    void updatePlaying(float dt);
    void updateCamera(float dt);
    void drawScreen(const char* title, const char* subtitle, Color bg);
    void drawTitle();
    void drawLevelComplete();
    void drawGlitchPanel();
    void drawBanner();
    void drawPlayingHud();

    World world;
    GameState state = GameState::Title;
    int level = 0;
    bool debugAllBugs = false;   // F6 : tous les bugs disponibles

    std::vector<std::unique_ptr<Glitch>> glitches;
    std::vector<Glitch*> active;

    // Bandeau d'information (debut de niveau, chute...)
    std::string bannerTitle;
    std::string bannerText;
    float bannerTime = 0.f;

    Camera3D camera{};
    float camYaw = 0.f;
    float camPitch = 0.35f;
    float camUp = 1.f;   // 1 normal, -1 retourne (gravite inversee), interpole
};
