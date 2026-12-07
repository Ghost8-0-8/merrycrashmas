#include "core/game.hpp"
#include "glitches/registry.hpp"
#include "level/level.hpp"
#include "player/player.hpp"
#include "ui/ui.hpp"
#include "boss/boss.hpp"
#include <algorithm>
#include <cmath>

namespace {
// --- Rythme de la partie ---
constexpr float kRoundTime = 120.f;       // secondes avant crash total
constexpr float kGlitchInterval = 20.f;   // un nouveau glitch toutes les N secondes
constexpr float kGlitchDuration = 30.f;   // duree de vie d'un glitch (> intervalle : ils se cumulent)

// --- Camera troisieme personne ---
constexpr float kCamDistance = 7.f;
constexpr float kCamTargetHeight = 1.f;
constexpr float kMouseSensitivity = 0.003f;
constexpr float kCamSmoothing = 10.f;
constexpr float kCamMargin = 0.3f;        // distance minimale camera / mur

bool insideSolid(const World& w, Vector3 pt)
{
    for (const Entity& e : w.entities) {
        if (!e.solid || e.kind == Kind::Reindeer) continue;
        if (std::fabs(pt.x - e.pos.x) < e.size.x / 2 + kCamMargin
            && std::fabs(pt.y - e.pos.y) < e.size.y / 2 + kCamMargin
            && std::fabs(pt.z - e.pos.z) < e.size.z / 2 + kCamMargin)
            return true;
    }
    return false;
}

// Rapproche la camera du lutin si un mur se trouve entre les deux
Vector3 unoccluded(const World& w, Vector3 target, Vector3 wanted)
{
    constexpr int kSteps = 40;
    Vector3 last = target;
    for (int i = 1; i <= kSteps; ++i) {
        float t = (float)i / kSteps;
        Vector3 pt = { target.x + (wanted.x - target.x) * t,
                       target.y + (wanted.y - target.y) * t,
                       target.z + (wanted.z - target.z) * t };
        if (insideSolid(w, pt)) return last;
        last = pt;
    }
    return wanted;
}
}

Game::Game()
{
    glitches = makeGlitches();
    camera.fovy = 60.f;
    camera.projection = CAMERA_PERSPECTIVE;
    reset();
}

Game::~Game() { stopAllGlitches(); }

void Game::reset()
{
    stopAllGlitches();
    world = World{};
    world.timeLeft = kRoundTime;
    buildWorkshop(world);
    glitchTimer = kGlitchInterval;
    camYaw = 0.f;
    camUp = 1.f;
    camera.position = { world.player.pos.x, world.player.pos.y + 4.f, world.player.pos.z - kCamDistance };
}

void Game::stopAllGlitches()
{
    for (auto& a : active) a.glitch->stop(world);
    active.clear();
    world.activeGlitches.clear();
}

void Game::triggerRandomGlitch()
{
    std::vector<Glitch*> candidates;
    for (auto& g : glitches) {
        bool running = std::any_of(active.begin(), active.end(),
                                   [&](const ActiveGlitch& a) { return a.glitch == g.get(); });
        if (!running) candidates.push_back(g.get());
    }
    if (candidates.empty()) return;
    Glitch* g = candidates[GetRandomValue(0, (int)candidates.size() - 1)];
    g->start(world);
    active.push_back({ g, kGlitchDuration });
    world.activeGlitches.push_back(g->name());
    playSfx(SFX_GLITCH);
    TraceLog(LOG_INFO, "GLITCH start : %s", g->name());
}

void Game::updateGlitches(float dt)
{
    glitchTimer -= dt;
    if (glitchTimer <= 0.f) {
        glitchTimer += kGlitchInterval;
        triggerRandomGlitch();
    }
    for (auto& a : active) {
        a.glitch->update(world, dt);
        a.remaining -= dt;
    }
    for (size_t i = 0; i < active.size();) {
        if (active[i].remaining > 0.f) { ++i; continue; }
        Glitch* g = active[i].glitch;
        g->stop(world);
        TraceLog(LOG_INFO, "GLITCH stop : %s", g->name());
        auto& names = world.activeGlitches;
        names.erase(std::find(names.begin(), names.end(), g->name()));
        active.erase(active.begin() + i);
    }
}

void Game::updateCamera(float dt)
{
    // Camera retournee quand la gravite est inversee
    float targetUp = world.gravity >= 0 ? 1.f : -1.f;
    camUp += (targetUp - camUp) * (1.f - std::exp(-6.f * dt));
    float up = camUp >= 0 ? 1.f : -1.f;

    Vector2 md = GetMouseDelta();
    camYaw -= md.x * kMouseSensitivity * up;
    camPitch += md.y * kMouseSensitivity;
    camPitch = std::clamp(camPitch, -0.2f, 1.2f);

    const Vec3& p = world.player.pos;
    Vector3 target = { p.x, p.y + camUp * kCamTargetHeight, p.z };
    float horiz = std::cos(camPitch) * kCamDistance;
    Vector3 wanted = {
        target.x - std::sin(camYaw) * horiz,
        target.y + camUp * std::sin(camPitch) * kCamDistance,
        target.z - std::cos(camYaw) * horiz,
    };
    wanted = unoccluded(world, target, wanted);
    float k = 1.f - std::exp(-kCamSmoothing * dt);
    camera.position.x += (wanted.x - camera.position.x) * k;
    camera.position.y += (wanted.y - camera.position.y) * k;
    camera.position.z += (wanted.z - camera.position.z) * k;
    camera.target = target;
    camera.up = { 0.f, camUp, 0.f };
    if (std::fabs(camUp) < 0.05f) camera.up = { 0.f, 0.05f, 0.f };   // evite un vecteur nul pendant le retournement
}

void Game::update(float dt)
{
    if (dt > 0.1f) dt = 0.1f;   // pas de tunnel a travers les murs apres un lag

    switch (state) {
    case GameState::Title:
    case GameState::Victory:
    case GameState::Defeat:
        if (IsKeyPressed(KEY_ENTER)) {
            reset();
            state = GameState::Playing;
            DisableCursor();
        }
        return;

    case GameState::Playing:
        // Touches de debug moteur (a retirer au gel du code si besoin)
        if (IsKeyPressed(KEY_F1)) triggerRandomGlitch();
        if (IsKeyPressed(KEY_F2)) world.gravity = -world.gravity;
        if (IsKeyPressed(KEY_F3)) world.noclip = !world.noclip;
        if (IsKeyPressed(KEY_F4)) world.stability = std::min(1.f, world.stability + 0.2f);

        world.timeLeft -= dt;
        updateGlitches(dt);
        updatePlayer(world, dt, camYaw, camUp < 0);
        updateCamera(dt);

        if (world.timeLeft <= 0.f) {
            world.timeLeft = 0.f;
            stopAllGlitches();
            playSfx(SFX_CRASH);
            state = GameState::Defeat;
            EnableCursor();
        } else if (world.stability >= 1.f) {
            stopAllGlitches();
            bossStart(world);
            state = GameState::Boss;
        }
        return;

    case GameState::Boss:
        updatePlayer(world, dt, camYaw, camUp < 0);
        updateCamera(dt);
        bossUpdate(world, dt);
        if (bossDone()) {
            playSfx(SFX_WIN);
            state = GameState::Victory;
            EnableCursor();
        }
        return;
    }
}

void Game::drawScreen(const char* title, const char* subtitle, Color bg)
{
    int w = GetScreenWidth(), h = GetScreenHeight();
    DrawRectangle(0, 0, w, h, bg);
    int tw = MeasureText(title, 64);
    DrawText(title, (w - tw) / 2, h / 2 - 80, 64, RAYWHITE);
    int sw = MeasureText(subtitle, 24);
    DrawText(subtitle, (w - sw) / 2, h / 2 + 10, 24, LIGHTGRAY);
}

void Game::draw()
{
    BeginDrawing();
    ClearBackground({ 20, 24, 40, 255 });

    BeginMode3D(camera);
    drawLevel(world);
    drawPlayer(world);
    for (auto& a : active) a.glitch->draw(world);
    EndMode3D();

    switch (state) {
    case GameState::Title:
        drawScreen("MERRY CRASH MASS", "Entree pour commencer  -  ZQSD/fleches, souris, Espace, E", { 10, 20, 40, 220 });
        break;
    case GameState::Playing:
        drawHUD(world);
        break;
    case GameState::Boss:
        bossDraw(world);
        drawHUD(world);
        break;
    case GameState::Victory:
        drawScreen("NOEL EST SAUVE", "Entree pour rejouer", { 20, 90, 40, 220 });
        break;
    case GameState::Defeat:
        drawScreen("CRASH TOTAL", "Entree pour rejouer", { 120, 20, 20, 220 });
        break;
    }
    EndDrawing();
}
