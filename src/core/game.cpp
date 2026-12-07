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
constexpr float kBannerDuration = 3.f;    // bandeau "nouveau bug" au centre de l'ecran
constexpr int kPanelWidth = 330;          // panneau des bugs, a droite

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

// Fleche qui flotte et pointe vers une cible (vers le bas, ou vers le haut sous le plafond)
void drawArrow(Vector3 at, float dir, Color c)
{
    float bob = std::sin((float)GetTime() * 4.f) * 0.15f;
    Vector3 tip = { at.x, at.y + dir * (0.6f + bob), at.z };
    Vector3 base = { at.x, at.y + dir * (1.2f + bob), at.z };
    DrawCylinderEx(base, tip, 0.3f, 0.f, 8, c);
    DrawCylinderEx({ base.x, base.y + dir * 0.6f, base.z }, base, 0.1f, 0.1f, 6, c);
}

void drawMarkers(const World& w)
{
    for (const Entity& e : w.entities) {
        if (!e.visible) continue;
        float dir = e.pos.y > 4.f ? -1.f : 1.f;   // cibles au plafond : fleche en dessous
        Vector3 top = { e.pos.x, e.pos.y + dir * e.size.y / 2, e.pos.z };
        if (!w.carryingGift && e.kind == Kind::Gift) drawArrow(top, dir, GOLD);
        if (w.carryingGift && e.kind == Kind::Chimney && !e.used) {
            drawArrow(top, dir, RED);
            // Colonne de lumiere pour reperer les cheminees de loin
            Vector3 far = { top.x, top.y + dir * 6.f, top.z };
            DrawCylinderEx(top, far, 0.4f, 0.4f, 8, { 255, 60, 40, 50 });
        }
    }
}

void drawCentered(const char* text, int y, int size, Color c)
{
    DrawText(text, (GetScreenWidth() - MeasureText(text, size)) / 2, y, size, c);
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
    banner = nullptr;
    bannerTime = 0.f;
    camYaw = 0.f;
    camUp = 1.f;
    camera.position = { world.player.pos.x, world.player.pos.y + 4.f, world.player.pos.z - kCamDistance };
}

void Game::stopAllGlitches()
{
    while (!active.empty()) stopGlitch(active.size() - 1);
    usedThisCycle.clear();
}

bool Game::isActive(const Glitch* g) const
{
    return std::any_of(active.begin(), active.end(), [&](const ActiveGlitch& a) { return a.glitch == g; });
}

void Game::startGlitch(Glitch* g)
{
    g->start(world);
    active.push_back({ g, kGlitchDuration });
    world.activeGlitches.push_back(g->name());
    usedThisCycle.push_back(g);
    if (usedThisCycle.size() >= glitches.size()) usedThisCycle.clear();
    banner = g;
    bannerTime = kBannerDuration;
    playSfx(SFX_GLITCH);
    TraceLog(LOG_INFO, "GLITCH start : %s", g->name());
}

void Game::stopGlitch(size_t i)
{
    Glitch* g = active[i].glitch;
    g->stop(world);
    TraceLog(LOG_INFO, "GLITCH stop : %s", g->name());
    auto& names = world.activeGlitches;
    auto it = std::find(names.begin(), names.end(), g->name());
    if (it != names.end()) names.erase(it);
    active.erase(active.begin() + i);
}

void Game::toggleGlitch(size_t index)
{
    if (index >= glitches.size()) return;
    Glitch* g = glitches[index].get();
    for (size_t i = 0; i < active.size(); ++i)
        if (active[i].glitch == g) { stopGlitch(i); return; }
    startGlitch(g);
}

void Game::triggerRandomGlitch()
{
    // Sac melange : chaque bug passe une fois avant qu'un bug ne revienne
    std::vector<Glitch*> candidates;
    for (auto& g : glitches) {
        bool used = std::find(usedThisCycle.begin(), usedThisCycle.end(), g.get()) != usedThisCycle.end();
        if (!used && !isActive(g.get())) candidates.push_back(g.get());
    }
    if (candidates.empty())
        for (auto& g : glitches)
            if (!isActive(g.get())) candidates.push_back(g.get());
    if (candidates.empty()) return;
    startGlitch(candidates[GetRandomValue(0, (int)candidates.size() - 1)]);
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
        if (active[i].remaining > 0.f) ++i;
        else stopGlitch(i);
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
        for (int k = 0; k < 9; ++k)
            if (IsKeyPressed(KEY_ONE + k)) toggleGlitch(k);   // debug : forcer / couper un bug precis
        if (IsKeyPressed(KEY_F2)) world.gravity = -world.gravity;
        if (IsKeyPressed(KEY_F3)) world.noclip = !world.noclip;
        if (IsKeyPressed(KEY_F4)) world.stability = std::min(1.f, world.stability + 0.2f);

        world.timeLeft -= dt;
        if (bannerTime > 0.f) bannerTime -= dt;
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

void Game::drawGlitchPanel()
{
    const int x = GetScreenWidth() - kPanelWidth - 10, y0 = 10;
    const int rowH = 58;
    int h = 70 + rowH * (int)glitches.size() + 30;
    DrawRectangle(x, y0, kPanelWidth, h, { 0, 0, 30, 170 });
    DrawRectangleLines(x, y0, kPanelWidth, h, { 80, 140, 255, 200 });
    DrawText("BUGS DU SERVEUR", x + 12, y0 + 10, 20, SKYBLUE);
    DrawText(TextFormat("Prochain bug dans %2.0f s", std::max(0.f, glitchTimer)), x + 12, y0 + 36, 16, LIGHTGRAY);

    for (size_t i = 0; i < glitches.size(); ++i) {
        const Glitch* g = glitches[i].get();
        int y = y0 + 64 + rowH * (int)i;
        float remaining = 0.f;
        for (const auto& a : active)
            if (a.glitch == g) remaining = a.remaining;
        bool on = remaining > 0.f;
        Color c = on ? Color{ 255, 90, 70, 255 } : Color{ 150, 150, 170, 255 };
        if (on) DrawRectangle(x + 4, y - 2, kPanelWidth - 8, rowH - 6, { 120, 20, 20, 120 });
        DrawText(TextFormat("[%d] %s", (int)i + 1, g->name()), x + 12, y, 18, c);
        DrawText(g->description(), x + 12, y + 22, 14, on ? RAYWHITE : GRAY);
        if (on) {
            float frac = remaining / kGlitchDuration;
            DrawRectangle(x + 12, y + 41, (int)((kPanelWidth - 24) * frac), 4, c);
            DrawText(TextFormat("%2.0f s", remaining), x + kPanelWidth - 46, y, 16, c);
        }
    }
    DrawText("1-4 : forcer / couper (debug)", x + 12, y0 + h - 24, 14, DARKGRAY);
}

void Game::drawBanner()
{
    if (bannerTime <= 0.f || !banner) return;
    // Bandeau a gauche du panneau des bugs pour ne pas le recouvrir
    int h = GetScreenHeight(), w = GetScreenWidth() - kPanelWidth - 20, y = h / 4;
    unsigned char alpha = (unsigned char)(255 * std::min(1.f, bannerTime));
    DrawRectangle(0, y - 10, w, 80, { 0, 0, 120, (unsigned char)(alpha * 0.7f) });
    const char* title = TextFormat("ERREUR FATALE : %s", banner->name());
    DrawText(title, (w - MeasureText(title, 30)) / 2, y, 30, { 255, 255, 255, alpha });
    const char* desc = banner->description();
    DrawText(desc, (w - MeasureText(desc, 22)) / 2, y + 40, 22, { 255, 220, 120, alpha });
}

void Game::draw()
{
    BeginDrawing();
    ClearBackground({ 20, 24, 40, 255 });

    BeginMode3D(camera);
    drawLevel(world);
    drawPlayer(world);
    if (state == GameState::Playing) drawMarkers(world);
    for (auto& a : active) a.glitch->draw(world);
    EndMode3D();

    switch (state) {
    case GameState::Title: {
        int h = GetScreenHeight();
        DrawRectangle(0, 0, GetScreenWidth(), h, { 10, 20, 40, 230 });
        int y = h / 2 - 200;
        drawCentered("MERRY CRASH MASS", y, 64, RAYWHITE);
        drawCentered("Le serveur du Pere Noel plante. Livre 5 cadeaux avant le crash total !", y + 100, 24, LIGHTGRAY);
        drawCentered("1. Ramasse un cadeau vert (fleche jaune)        2. Pose-le dans une cheminee en brique (fleche rouge)", y + 140, 20, GOLD);
        drawCentered("Toutes les 20 s un bug apparait : gravite inversee, murs traversables...", y + 180, 20, LIGHTGRAY);
        drawCentered("Ne les subis pas, utilise-les : certaines cheminees et cadeaux ne s'atteignent qu'avec eux.", y + 206, 20, LIGHTGRAY);
        drawCentered("ZQSD / fleches : bouger     Souris : camera     Espace : sauter     E : ramasser / livrer", y + 260, 20, SKYBLUE);
        drawCentered("Entree pour commencer", y + 320, 28, RAYWHITE);
        break;
    }
    case GameState::Playing: {
        drawHUD(world);
        int h = GetScreenHeight();
        int delivered = (int)std::lround(world.stability / kStabilityPerGift);
        int needed = (int)std::lround(1.f / kStabilityPerGift);
        const char* goal = world.carryingGift
            ? "Livre le cadeau dans une cheminee (fleche rouge)"
            : "Ramasse un cadeau (fleche jaune)";
        DrawRectangle(0, h - 70, GetScreenWidth(), 70, { 0, 0, 0, 140 });
        drawCentered(goal, h - 60, 24, world.carryingGift ? RED : GOLD);
        drawCentered(TextFormat("Cadeaux livres : %d / %d", delivered, needed), h - 30, 20, RAYWHITE);
        if (canPickup(world)) drawCentered("[E] Ramasser", h - 120, 30, RAYWHITE);
        if (canDeliver(world)) drawCentered("[E] Livrer", h - 120, 30, RAYWHITE);
        drawGlitchPanel();
        drawBanner();
        break;
    }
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
