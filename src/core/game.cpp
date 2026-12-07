#include "core/game.hpp"
#include "glitches/registry.hpp"
#include "level/level.hpp"
#include "player/player.hpp"
#include "ui/ui.hpp"
#include "boss/boss.hpp"
#include <algorithm>
#include <cmath>

namespace {
// --- Interface ---
constexpr float kIntroBannerDuration = 5.f;   // titre + consigne au debut d'un niveau
constexpr float kFallBannerDuration = 2.f;
constexpr int kPanelWidth = 330;              // panneau des bugs, a droite

// --- Camera troisieme personne ---
constexpr float kCamDistance = 7.f;
constexpr float kCamTargetHeight = 1.f;
constexpr float kMouseSensitivity = 0.003f;
constexpr float kCamSmoothing = 10.f;
constexpr float kCamMargin = 0.3f;            // distance minimale camera / mur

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

// Fleche qui flotte et pointe vers une cible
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
        if (!w.carryingGift && e.kind == Kind::Gift)
            drawArrow({ e.pos.x, e.pos.y + e.size.y / 2, e.pos.z }, 1.f, GOLD);
        if (w.carryingGift && e.kind == Kind::Chimney && !e.used) {
            float dir = isCeilingMounted(e) ? -1.f : 1.f;   // cheminee au plafond : fleche en dessous
            Vector3 top = { e.pos.x, e.pos.y + dir * e.size.y / 2, e.pos.z };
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
    startLevel(0);
}

Game::~Game() { stopAllGlitches(); }

int Game::bugsAvailable() const
{
    int n = debugAllBugs ? (int)glitches.size() : levelInfo(level).bugs;
    return std::min(n, (int)glitches.size());
}

void Game::startLevel(int index)
{
    stopAllGlitches();
    level = index;
    float stability = world.stability;
    world = World{};
    world.stability = stability;
    buildLevel(world, index);
    bannerTitle = TextFormat("NIVEAU %d : %s", index, levelInfo(index).name);
    bannerText = levelInfo(index).intro;
    bannerTime = kIntroBannerDuration;
    camYaw = 1.5708f;   // les niveaux se lisent de gauche (depart) a droite
    camUp = 1.f;
    camera.position = { world.player.pos.x - kCamDistance, world.player.pos.y + 4.f, world.player.pos.z };
}

void Game::stopAllGlitches()
{
    for (Glitch* g : active) g->stop(world);
    active.clear();
    world.activeGlitches.clear();
}

bool Game::isActive(const Glitch* g) const
{
    return std::find(active.begin(), active.end(), g) != active.end();
}

void Game::toggleGlitch(size_t index)
{
    if ((int)index >= bugsAvailable()) return;   // bug pas encore debloque
    Glitch* g = glitches[index].get();
    auto it = std::find(active.begin(), active.end(), g);
    if (it != active.end()) {
        g->stop(world);
        active.erase(it);
        auto& names = world.activeGlitches;
        names.erase(std::find(names.begin(), names.end(), g->name()));
        TraceLog(LOG_INFO, "GLITCH stop : %s", g->name());
    } else {
        g->start(world);
        active.push_back(g);
        world.activeGlitches.push_back(g->name());
        playSfx(SFX_GLITCH);
        TraceLog(LOG_INFO, "GLITCH start : %s", g->name());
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

void Game::updatePlaying(float dt)
{
    // Bugs debloques : actives / coupes a volonte
    for (int k = 0; k < 9; ++k)
        if (IsKeyPressed(KEY_ONE + k)) toggleGlitch(k);

    // Touches de debug moteur
    if (IsKeyPressed(KEY_F5))   // termine le niveau
        for (Entity& e : world.entities) if (e.kind == Kind::Chimney) e.used = true;
    if (IsKeyPressed(KEY_F6)) debugAllBugs = !debugAllBugs;

    world.timeLeft -= dt;
    if (bannerTime > 0.f) bannerTime -= dt;
    for (Glitch* g : active) g->update(world, dt);
    updatePlayer(world, dt, camYaw, camUp < 0);
    updateCamera(dt);

    if (isOutOfLevel(world)) {
        respawnPlayer(world);
        playSfx(SFX_CRASH);
        bannerTitle = "SEGMENTATION FAULT";
        bannerText = "Tombe hors du niveau : retour au depart";
        bannerTime = kFallBannerDuration;
    }

    int total = chimneyCount(world), done = chimneysDelivered(world);
    world.stability = (level + (total ? (float)done / total : 1.f)) / levelCount();

    if (total > 0 && done == total) {
        stopAllGlitches();
        playSfx(SFX_WIN);
        state = GameState::LevelComplete;
        EnableCursor();
    } else if (world.timeLeft <= 0.f) {
        world.timeLeft = 0.f;
        stopAllGlitches();
        playSfx(SFX_CRASH);
        state = GameState::Defeat;
        EnableCursor();
    }
}

void Game::update(float dt)
{
    if (dt > 0.1f) dt = 0.1f;   // pas de tunnel a travers les murs apres un lag

    switch (state) {
    case GameState::Title:
    case GameState::Victory:
        if (IsKeyPressed(KEY_ENTER)) {
            world.stability = 0.f;
            startLevel(0);
            state = GameState::Playing;
            DisableCursor();
        }
        return;

    case GameState::Defeat:   // on recommence le meme niveau
        if (IsKeyPressed(KEY_ENTER)) {
            world.stability = (float)level / levelCount();
            startLevel(level);
            state = GameState::Playing;
            DisableCursor();
        }
        return;

    case GameState::LevelComplete:
        if (IsKeyPressed(KEY_ENTER)) {
            if (level + 1 < levelCount()) {
                startLevel(level + 1);
                state = GameState::Playing;
                DisableCursor();
            } else {
                world.stability = 1.f;
                bossStart(world);
                state = GameState::Boss;
            }
        }
        return;

    case GameState::Playing:
        updatePlaying(dt);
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

void Game::drawTitle()
{
    int h = GetScreenHeight();
    DrawRectangle(0, 0, GetScreenWidth(), h, { 10, 20, 40, 230 });
    int y = h / 2 - 220;
    drawCentered("MERRY CRASH MASS", y, 64, RAYWHITE);
    drawCentered("Nuit du 24. Le serveur du Pere Noel plante de plus en plus.", y + 100, 24, LIGHTGRAY);
    drawCentered("Dans chaque piece, livre un cadeau dans chaque cheminee avant le crash.", y + 134, 22, GOLD);
    drawCentered("Ramasse un cadeau (fleche jaune), pose-le dans une cheminee (fleche rouge).", y + 164, 20, GOLD);
    drawCentered("A chaque niveau termine, le serveur plante un peu plus : tu gagnes un bug a utiliser.", y + 210, 20, LIGHTGRAY);
    drawCentered("Les bugs se cumulent et les pieces deviennent plus vicieuses.", y + 236, 20, LIGHTGRAY);
    drawCentered("ZQSD / fleches : bouger    Souris : camera    Espace : sauter    E : ramasser / livrer    1-4 : bugs",
                 y + 290, 18, SKYBLUE);
    drawCentered("Entree pour commencer", y + 350, 28, RAYWHITE);
}

void Game::drawLevelComplete()
{
    int h = GetScreenHeight();
    bool last = level + 1 >= levelCount();
    DrawRectangle(0, 0, GetScreenWidth(), h, { 0, 0, 110, 235 });   // ecran bleu
    int y = h / 2 - 170;
    drawCentered(TextFormat("NIVEAU %d TERMINE", level), y, 56, RAYWHITE);
    if (last) {
        drawCentered("Le serveur central ne repond plus...", y + 100, 26, LIGHTGRAY);
        drawCentered("Un ecran bleu geant bloque la tournee du Pere Noel.", y + 136, 26, LIGHTGRAY);
        drawCentered("Entree pour l'affronter", y + 230, 28, RAYWHITE);
        return;
    }
    int unlocked = levelInfo(level + 1).bugs - 1;   // bug debloque pour le niveau suivant
    drawCentered("*** STOP 0x0000002A : SANTA_SERVER_EXCEPTION ***", y + 90, 22, LIGHTGRAY);
    if (unlocked >= 0 && unlocked < (int)glitches.size()) {
        const Glitch* g = glitches[unlocked].get();
        drawCentered("NOUVEAU BUG DEBLOQUE", y + 140, 28, GOLD);
        drawCentered(TextFormat("[%d] %s", unlocked + 1, g->name()), y + 180, 36, RAYWHITE);
        drawCentered(g->description(), y + 226, 24, SKYBLUE);
        drawCentered(TextFormat("Appuie sur %d pour l'activer ou le couper, quand tu veux.", unlocked + 1), y + 262, 20, LIGHTGRAY);
    }
    drawCentered(TextFormat("Entree : niveau %d - %s", level + 1, levelInfo(level + 1).name), y + 320, 24, RAYWHITE);
}

void Game::drawGlitchPanel()
{
    const int x = GetScreenWidth() - kPanelWidth - 10, y0 = 10;
    const int rowH = 52;
    int h = 46 + rowH * (int)glitches.size() + 26;
    DrawRectangle(x, y0, kPanelWidth, h, { 0, 0, 30, 170 });
    DrawRectangleLines(x, y0, kPanelWidth, h, { 80, 140, 255, 200 });
    DrawText("BUGS DEBLOQUES", x + 12, y0 + 10, 20, SKYBLUE);

    int available = bugsAvailable();
    for (int i = 0; i < (int)glitches.size(); ++i) {
        const Glitch* g = glitches[i].get();
        int y = y0 + 42 + rowH * i;
        if (i >= available) {
            DrawText(TextFormat("[%d] ????????", i + 1), x + 12, y, 18, { 70, 70, 90, 255 });
            DrawText("Verrouille", x + 12, y + 22, 14, { 70, 70, 90, 255 });
            continue;
        }
        bool on = isActive(g);
        Color c = on ? Color{ 255, 90, 70, 255 } : Color{ 190, 190, 210, 255 };
        if (on) DrawRectangle(x + 4, y - 4, kPanelWidth - 8, rowH - 4, { 120, 20, 20, 140 });
        DrawText(TextFormat("[%d] %s", i + 1, g->name()), x + 12, y, 18, c);
        DrawText(g->description(), x + 12, y + 22, 14, on ? RAYWHITE : GRAY);
        DrawText(on ? "ON" : "OFF", x + kPanelWidth - 42, y, 18, on ? c : DARKGRAY);
    }
    DrawText(available > 0 ? "Touches 1-4 : activer / couper" : "Aucun bug... pour l'instant",
             x + 12, y0 + h - 22, 14, GRAY);
}

void Game::drawBanner()
{
    if (bannerTime <= 0.f || bannerTitle.empty()) return;
    // Bandeau a gauche du panneau des bugs pour ne pas le recouvrir
    int h = GetScreenHeight(), w = GetScreenWidth() - kPanelWidth - 20, y = h / 4;
    unsigned char alpha = (unsigned char)(255 * std::min(1.f, bannerTime));
    DrawRectangle(0, y - 10, w, 80, { 0, 0, 120, (unsigned char)(alpha * 0.7f) });
    const char* title = bannerTitle.c_str();
    const char* text = bannerText.c_str();
    DrawText(title, (w - MeasureText(title, 28)) / 2, y, 28, { 255, 255, 255, alpha });
    DrawText(text, (w - MeasureText(text, 20)) / 2, y + 40, 20, { 255, 220, 120, alpha });
}

void Game::drawPlayingHud()
{
    drawHUD(world);
    int h = GetScreenHeight();
    const char* goal = world.carryingGift
        ? "Livre le cadeau dans une cheminee (fleche rouge)"
        : "Ramasse un cadeau (fleche jaune)";
    DrawRectangle(0, h - 70, GetScreenWidth(), 70, { 0, 0, 0, 140 });
    drawCentered(goal, h - 60, 24, world.carryingGift ? RED : GOLD);
    drawCentered(TextFormat("Niveau %d / %d  -  Cheminees : %d / %d", level, levelCount() - 1,
                            chimneysDelivered(world), chimneyCount(world)), h - 30, 20, RAYWHITE);
    if (canPickup(world)) drawCentered("[E] Ramasser", h - 120, 30, RAYWHITE);
    if (canDeliver(world)) drawCentered("[E] Livrer", h - 120, 30, RAYWHITE);
    drawGlitchPanel();
    drawBanner();
}

void Game::draw()
{
    BeginDrawing();
    ClearBackground({ 20, 24, 40, 255 });

    BeginMode3D(camera);
    drawLevel(world);
    drawPlayer(world);
    if (state == GameState::Playing) drawMarkers(world);
    for (Glitch* g : active) g->draw(world);
    EndMode3D();

    switch (state) {
    case GameState::Title: drawTitle(); break;
    case GameState::Playing: drawPlayingHud(); break;
    case GameState::LevelComplete: drawLevelComplete(); break;
    case GameState::Boss:
        bossDraw(world);
        drawHUD(world);
        break;
    case GameState::Victory:
        drawScreen("NOEL EST SAUVE", "Entree pour rejouer", { 20, 90, 40, 220 });
        break;
    case GameState::Defeat:
        drawScreen("CRASH TOTAL", "Temps ecoule. Entree pour reessayer le niveau", { 120, 20, 20, 220 });
        break;
    }
    EndDrawing();
}
