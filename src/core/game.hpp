#pragma once
#include "core/contract.hpp"
#include "raylib.h"

enum class GameState { Title, Playing, Boss, Victory, Defeat };

class Game {
public:
    Game();
    ~Game();
    void update(float dt);
    void draw();

private:
    struct ActiveGlitch { Glitch* glitch; float remaining; };

    void reset();
    void stopAllGlitches();
    void triggerRandomGlitch();
    void startGlitch(Glitch* g);
    void stopGlitch(size_t activeIndex);
    void toggleGlitch(size_t glitchIndex);
    bool isActive(const Glitch* g) const;
    void drawGlitchPanel();
    void drawBanner();
    void updateGlitches(float dt);
    void updateCamera(float dt);
    void drawScreen(const char* title, const char* subtitle, Color bg);

    World world;
    GameState state = GameState::Title;
    std::vector<std::unique_ptr<Glitch>> glitches;
    std::vector<ActiveGlitch> active;
    std::vector<Glitch*> usedThisCycle;   // sac melange : bugs deja tires dans ce cycle
    float glitchTimer = 0.f;
    const Glitch* banner = nullptr;
    float bannerTime = 0.f;
    Camera3D camera{};
    float camYaw = 0.f;
    float camPitch = 0.35f;
    float camUp = 1.f;   // 1 normal, -1 retourne (gravite inversee), interpole
};
