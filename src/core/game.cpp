#include "core/game.hpp"
#include "core/settings.hpp"
#include "glitches/registry.hpp"
#include "glitches/screen_glitch.hpp"
#include "level/level.hpp"
#include "player/player.hpp"
#include "ui/ui.hpp"
#include "boss/boss.hpp"
#include <algorithm>
#include <cmath>

namespace {
// --- Transition vers le niveau suivant (gros glitch plein ecran) ---
constexpr float kTransitionDuration = 1.5f;   // secondes ; le niveau change au pic, vers 0,5

// --- Interface ---
constexpr float kIntroBannerDuration = 5.f;   // titre + consigne au debut d'un niveau
constexpr float kFallBannerDuration = 2.f;
constexpr int kPanelWidth = 330;              // panneau des bugs, a droite

// --- Surchauffe du serveur : un bug seul est gratuit, chaque bug en plus fait chauffer ---
constexpr float kHeatPerExtraBug = 0.08f;     // par seconde et par bug actif au-dela du premier (2 bugs : 12,5 s)
constexpr float kCoolOneBug = 0.05f;          // par seconde avec un seul bug actif
constexpr float kCoolNoBug = 0.2f;            // par seconde sans aucun bug actif
constexpr float kHeatWarning = 0.75f;         // la jauge clignote au-dela

// --- Retours visuels ---
constexpr float kShakeDecay = 10.f;           // 1/s, amortissement de la secousse
constexpr float kGlitchDecay = 2.5f;          // par seconde, parasites d'un evenement
constexpr float kFlashDecay = 3.f;            // par seconde, opacite du flash
constexpr float kFovKick = 14.f;              // degres en plus quand la gravite s'inverse
constexpr float kFovDecay = 5.f;              // 1/s
constexpr float kGlitchRate = 10.f;           // motifs de parasites par seconde (bas : pas de clignotement agressif)
constexpr float kGlitchMaxShift = 80.f;       // px, decalage max d'une bande d'ecran
constexpr float kHeatGlitchStart = 0.5f;      // la surchauffe brouille l'ecran au-dela
const Color kCrashColor = { 255, 40, 40, 255 };
// Une couleur par bug (dans l'ordre du registre) pour le flash d'activation
const Color kBugColors[] = {
    { 80, 200, 255, 255 }, { 255, 80, 200, 255 }, { 120, 255, 120, 255 }, { 255, 220, 80, 255 },
    { 160, 120, 255, 255 }, { 255, 140, 60, 255 }, { 80, 255, 220, 255 }, { 255, 110, 110, 255 },
};
Color bugColor(size_t i) { return kBugColors[i % (sizeof(kBugColors) / sizeof(kBugColors[0]))]; }

// Pseudo-aleatoire stable (0..1) : un motif de parasites tient 1/kGlitchRate s
float hash01(int i)
{
    unsigned h = (unsigned)i * 2654435761u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return (h & 0xFFFF) / 65535.f;
}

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

// Identifiants des boutons de menu
enum MenuId {
    ID_CONTINUE, ID_NEW_GAME, ID_LEVEL_SELECT, ID_SETTINGS, ID_CONTROLS, ID_QUIT,
    ID_RESUME, ID_RESTART, ID_MAIN_MENU, ID_NEXT_LEVEL, ID_BACK,
    ID_LEVEL_0 = 100,   // ID_LEVEL_0 + i : niveau i
};
}

Game::Game()
{
    glitches = makeGlitches();
    camera.fovy = settings().fov;
    camera.projection = CAMERA_PERSPECTIVE;
    startLevel(0);   // decor du menu principal
    openMenu(GameState::MainMenu);
}

Game::~Game()
{
    stopAllGlitches();
    if (sceneTarget.id != 0) UnloadRenderTexture(sceneTarget);
}

int Game::bugsAvailable() const
{
    int n = debugAllBugs ? (int)glitches.size() : levelInfo(level).bugs;
    return std::min(n, (int)glitches.size());
}

void Game::startLevel(int index)
{
    stopAllGlitches();
    glitches = makeGlitches();   // etat interne des glitchs remis a zero (historique du rollback...)
    level = index;
    heat = 0.f;
    fxShake = fxGlitch = fxFlash = fxFov = 0.f;
    lastGravitySign = 1.f;
    lastDelivered = 0;
    world = World{};
    world.stability = (float)index / levelCount();
    buildLevel(world, index);
    bannerTitle = TextFormat("NIVEAU %d : %s", index, levelInfo(index).name);
    bannerText = levelInfo(index).intro;
    bannerTime = kIntroBannerDuration;
    camYaw = 1.5708f;   // les niveaux se lisent de gauche (depart) a droite
    camUp = 1.f;
    camera.position = { world.player.pos.x - kCamDistance, world.player.pos.y + 4.f, world.player.pos.z };
    if (index > settings().maxLevelReached) {
        settings().maxLevelReached = index;
        saveSettings();
    }
}

void Game::play(int index)
{
    startLevel(index);
    resume();
}

void Game::resume()
{
    state = GameState::Playing;
    DisableCursor();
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
    if (index >= glitches.size()) return;
    Glitch* g = glitches[index].get();
    // Bug pas encore debloque (un bug deja actif reste coupable, ex. apres avoir quitte le debug F6)
    if ((int)index >= bugsAvailable() && !isActive(g)) return;
    if (g->instant()) {
        Entity saved = world.player;
        bool wasStuck = playerStuck(world);
        g->start(world);
        g->stop(world);
        if (!wasStuck && playerStuck(world) && !unstickPlayer(world)) {
            // Aucune place libre a l'arrivee (ex. retour en arriere dans un conduit, lutin regrandi) : annule
            world.player = saved;
            showBanner("OUT OF MEMORY", TextFormat("Pas assez de place a l'arrivee pour %s", g->name()));
            playSfx(SFX_CRASH);
            return;
        }
        resetPlayerMotion();
        feedback(0.1f, 0.45f, bugColor(index), 0.3f);
        playSfx(SFX_GLITCH);
        TraceLog(LOG_INFO, "GLITCH instant : %s", g->name());
        return;
    }
    auto it = std::find(active.begin(), active.end(), g);
    bool wasStuck = playerStuck(world);
    if (it != active.end()) {
        g->stop(world);
        if (playerStuck(world)) {
            if (!wasStuck) {
                // Couper ce bug coincerait le lutin dans un solide (clipping dans un mur, lutin qui
                // regrandit sous un conduit) : refuse, il faut d'abord se degager
                g->start(world);
                showBanner("ACCESS DENIED", TextFormat("%s ne se coupe pas ici : sors d'abord", g->name()));
                playSfx(SFX_CRASH);
                return;
            }
            unstickPlayer(world);   // deja coince avant : on le sort
        }
        active.erase(it);
        feedback(0.06f, 0.2f, bugColor(index), 0.1f);
        auto& names = world.activeGlitches;
        names.erase(std::find(names.begin(), names.end(), g->name()));
        TraceLog(LOG_INFO, "GLITCH stop : %s", g->name());
    } else {
        g->start(world);
        // Un solide est apparu sur le lutin (copie de renne) : on le pose dessus ou a cote
        if (!wasStuck && playerStuck(world) && !unstickPlayer(world)) {
            g->stop(world);
            showBanner("OUT OF MEMORY", TextFormat("Pas assez de place ici pour %s", g->name()));
            playSfx(SFX_CRASH);
            return;
        }
        active.push_back(g);
        world.activeGlitches.push_back(g->name());
        feedback(0.12f, 0.35f, bugColor(index), 0.25f);
        playSfx(SFX_GLITCH);
        TraceLog(LOG_INFO, "GLITCH start : %s", g->name());
    }
}

void Game::updateHeat(float dt)
{
    int n = (int)active.size();   // les bugs instantanes (retour en arriere) ne restent pas actifs
    if (n >= 2) heat += (n - 1) * kHeatPerExtraBug * dt;
    else heat -= (n == 1 ? kCoolOneBug : kCoolNoBug) * dt;
    heat = std::clamp(heat, 0.f, 1.f);
    if (heat < 1.f) return;
    // Surchauffe : le serveur coupe tous les bugs et renvoie le lutin au depart
    stopAllGlitches();
    respawnPlayer(world);
    heat = 0.f;
    playSfx(SFX_CRASH);
    showBanner("CPU OVERHEAT", "Trop de bugs en meme temps : tout est coupe, retour au depart");
    feedback(0.4f, 1.f, kCrashColor, 0.45f);   // plus fort qu'un plantage ordinaire
    TraceLog(LOG_INFO, "GLITCH surchauffe : tous les bugs coupes");
}

void Game::showBanner(const char* title, const char* text)
{
    bannerTitle = title;
    bannerText = text;
    bannerTime = kFallBannerDuration;
    // Ces bandeaux annoncent tous un plantage (chute, piege, bug refuse) : flash rouge et parasites
    feedback(0.25f, 0.6f, kCrashColor, 0.35f);
}

void Game::feedback(float shake, float glitch, Color flash, float flashAlpha)
{
    fxShake = std::max(fxShake, shake);
    fxGlitch = std::max(fxGlitch, glitch);
    if (flashAlpha >= fxFlash) {
        fxFlash = flashAlpha;
        fxFlashColor = flash;
    }
}

void Game::updateFx(float dt)
{
    fxShake *= std::exp(-kShakeDecay * dt);
    fxFov *= std::exp(-kFovDecay * dt);
    fxGlitch = std::max(0.f, fxGlitch - kGlitchDecay * dt);
    fxFlash = std::max(0.f, fxFlash - kFlashDecay * dt);
}

float Game::glitchAmount() const
{
    float g = fxGlitch;
    if (state == GameState::Playing || state == GameState::Paused) {
        // Surchauffe : l'ecran se brouille de plus en plus, avec des pics une fois dans le rouge
        float h = std::clamp((heat - kHeatGlitchStart) / (1.f - kHeatGlitchStart), 0.f, 1.f);
        g = std::max(g, 0.35f * h);
        if (heat >= kHeatWarning && hash01((int)(GetTime() * 4.f)) > 0.6f) g = std::max(g, 0.7f);
    }
    return std::min(g, 1.f);
}

void Game::updateCamera(float dt)
{
    // Camera retournee quand la gravite est inversee
    float targetUp = world.gravity >= 0 ? 1.f : -1.f;
    camUp += (targetUp - camUp) * (1.f - std::exp(-6.f * dt));
    float up = camUp >= 0 ? 1.f : -1.f;

    const Settings& st = settings();
    Vector2 md = GetMouseDelta();
    float sens = kMouseSensitivity * st.mouseSensitivity;
    camYaw -= md.x * sens * up;
    camPitch += md.y * sens * (st.invertY ? -1.f : 1.f);
    camPitch = std::clamp(camPitch, -0.2f, 1.2f);

    // Camera rapprochee quand le lutin est miniature
    float scale = std::clamp(world.player.size.y / 1.2f, 0.3f, 1.f);
    float dist = kCamDistance * std::max(scale, 0.4f);
    const Vec3& p = world.player.pos;
    Vector3 target = { p.x, p.y + camUp * kCamTargetHeight * scale, p.z };
    float horiz = std::cos(camPitch) * dist;
    Vector3 wanted = {
        target.x - std::sin(camYaw) * horiz,
        target.y + camUp * std::sin(camPitch) * dist,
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

void Game::orbitCamera(float dt)
{
    // Vue d'ensemble du niveau qui tourne lentement, en restant dans la piece
    static float angle = 0.f;
    angle += dt * 0.12f;
    float h = levelInfo(level).height;
    camera.target = { 0.f, h * 0.2f, 0.f };
    camera.position = { std::sin(angle) * 7.5f, h * 0.8f, std::cos(angle) * 5.f };
    camera.up = { 0.f, 1.f, 0.f };
}

void Game::updatePlaying(float dt)
{
    if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_P)) { openMenu(GameState::Paused); return; }
    if (IsKeyPressed(KEY_R)) { play(level); return; }

    // Bugs debloques : actives / coupes a volonte
    for (int k = 0; k < 9; ++k)
        if (IsKeyPressed(KEY_ONE + k)) toggleGlitch(k);

    // Touches de debug moteur
    if (IsKeyPressed(KEY_F5))   // termine le niveau
        for (Entity& e : world.entities) if (e.kind == Kind::Chimney) e.used = true;
    if (IsKeyPressed(KEY_F6)) debugAllBugs = !debugAllBugs;

    world.timeLeft -= dt;
    if (bannerTime > 0.f) bannerTime -= dt;
    for (int i = 0; i < bugsAvailable(); ++i) glitches[i]->tick(world, dt);
    for (Glitch* g : active) g->update(world, dt);
    bool crushed = updateMovers(world, dt);
    updatePlayer(world, dt, camYaw, camUp < 0);
    updateCamera(dt);
    updateHeat(dt);

    // Gravite qui s'inverse : le champ de vision s'ouvre d'un coup puis revient
    float gravitySign = world.gravity >= 0 ? 1.f : -1.f;
    if (gravitySign != lastGravitySign) {
        fxFov = kFovKick;
        lastGravitySign = gravitySign;
    }

    if (isOutOfLevel(world)) {
        respawnPlayer(world);
        playSfx(SFX_CRASH);
        showBanner("SEGMENTATION FAULT", "Tombe hors du niveau : retour au depart");
    } else if (crushed || touchesHazard(world)) {
        respawnPlayer(world);
        playSfx(SFX_CRASH);
        showBanner("KERNEL PANIC", "Ecrase par un piege ou une plateforme : retour au depart");
    }

    int total = chimneyCount(world), done = chimneysDelivered(world);
    if (done > lastDelivered) feedback(0.05f, 0.f, GOLD, 0.2f);   // livraison : flash dore
    lastDelivered = done;
    world.stability = (level + (total ? (float)done / total : 1.f)) / levelCount();

    if (total > 0 && done == total) {
        stopAllGlitches();
        playSfx(SFX_WIN);
        if (level + 1 < levelCount() && level + 1 > settings().maxLevelReached) {
            settings().maxLevelReached = level + 1;   // le niveau suivant est debloque
            saveSettings();
        }
        openMenu(GameState::LevelComplete);
        playLevelUp();
    } else if (world.timeLeft <= 0.f) {
        world.timeLeft = 0.f;
        stopAllGlitches();
        playSfx(SFX_CRASH);
        openMenu(GameState::Defeat);
    }
}

void Game::openMenu(GameState s)
{
    if (s == GameState::Settings || s == GameState::Controls || s == GameState::LevelSelect) {
        bool fromSub = state == GameState::Settings || state == GameState::Controls || state == GameState::LevelSelect;
        if (!fromSub) returnState = state;
    }
    state = s;
    EnableCursor();
    menu.clear();
    Settings& st = settings();
    switch (s) {
    case GameState::MainMenu: {
        int cont = std::min(st.maxLevelReached, levelCount() - 1);
        menu.button(ID_CONTINUE, TextFormat("Continuer  (niveau %d)", cont), cont > 0);
        menu.button(ID_NEW_GAME, "Nouvelle partie");
        menu.button(ID_LEVEL_SELECT, "Choisir un niveau");
        menu.button(ID_SETTINGS, "Parametres");
        menu.button(ID_CONTROLS, "Comment jouer");
        menu.button(ID_QUIT, "Quitter");
        break;
    }
    case GameState::LevelSelect:
        for (int i = 0; i < levelCount(); ++i)
            menu.button(ID_LEVEL_0 + i,
                        i <= st.maxLevelReached ? TextFormat("%d - %s", i, levelInfo(i).name)
                                                : TextFormat("%d - ???  (verrouille)", i),
                        i <= st.maxLevelReached);
        menu.button(ID_BACK, "Retour");
        break;
    case GameState::Settings:
        menu.slider("Sensibilite souris", &st.mouseSensitivity, 0.2f, 3.f, 0.1f, "x%.1f", 1.f);
        menu.toggle("Inverser l'axe vertical", &st.invertY);
        menu.slider("Champ de vision", &st.fov, 45.f, 100.f, 5.f, "%.0f deg", 1.f);
        menu.slider("Volume general", &st.masterVolume, 0.f, 1.f, 0.05f);
        menu.slider("Volume musique", &st.musicVolume, 0.f, 1.f, 0.05f);
        menu.slider("Volume effets", &st.sfxVolume, 0.f, 1.f, 0.05f);
        menu.toggle("Plein ecran (F11)", &st.fullscreen);
        menu.toggle("Afficher les FPS", &st.showFps);
        menu.toggle("Effets de glitch a l'ecran", &st.screenFx);
        menu.button(ID_BACK, "Retour");
        break;
    case GameState::Controls:
        menu.button(ID_BACK, "Retour");
        break;
    case GameState::Paused:
        menu.button(ID_RESUME, "Reprendre");
        menu.button(ID_RESTART, "Recommencer le niveau  (R)");
        menu.button(ID_SETTINGS, "Parametres");
        menu.button(ID_CONTROLS, "Comment jouer");
        menu.button(ID_MAIN_MENU, "Menu principal");
        menu.button(ID_QUIT, "Quitter le jeu");
        break;
    case GameState::LevelComplete:
        menu.button(ID_NEXT_LEVEL, level + 1 < levelCount() ? "Niveau suivant" : "Affronter l'ecran bleu");
        menu.button(ID_MAIN_MENU, "Menu principal");
        break;
    case GameState::Defeat:
        menu.button(ID_RESTART, "Reessayer le niveau");
        menu.button(ID_MAIN_MENU, "Menu principal");
        break;
    case GameState::Victory:
        menu.button(ID_MAIN_MENU, "Menu principal");
        menu.button(ID_QUIT, "Quitter");
        break;
    case GameState::Playing:
    case GameState::Boss:
        DisableCursor();
        break;
    }
}

void Game::handleMenu(int id)
{
    if (id == Menu::kBack) {
        switch (state) {
        case GameState::Paused: resume(); return;
        case GameState::LevelSelect:
        case GameState::Settings:
        case GameState::Controls: id = ID_BACK; break;
        default: return;
        }
    }
    if (id >= ID_LEVEL_0) { play(id - ID_LEVEL_0); return; }
    switch (id) {
    case ID_CONTINUE: play(std::min(settings().maxLevelReached, levelCount() - 1)); break;
    case ID_NEW_GAME: play(0); break;
    case ID_LEVEL_SELECT: openMenu(GameState::LevelSelect); break;
    case ID_SETTINGS: openMenu(GameState::Settings); break;
    case ID_CONTROLS: openMenu(GameState::Controls); break;
    case ID_QUIT: quitRequested = true; break;
    case ID_RESUME: resume(); break;
    case ID_RESTART: play(level); break;
    case ID_MAIN_MENU:
        startLevel(0);
        openMenu(GameState::MainMenu);
        break;
    case ID_NEXT_LEVEL: nextLevel(); break;
    case ID_BACK:
        if (state == GameState::Settings) saveSettings();
        openMenu(returnState);
        break;
    }
}

void Game::nextLevel()
{
    if (nextLevelPending) return;
    if (!settings().screenFx) { goToNextLevel(); return; }   // effets coupes : transition directe
    nextLevelPending = true;
    startScreenGlitch(kTransitionDuration);
    playGlitchSfx(GLITCH_SFX_2, 0.7f);   // l'image decroche
}

void Game::goToNextLevel()
{
    if (level + 1 < levelCount()) play(level + 1);
    else {
        world.stability = 1.f;
        bossStart(world);
        state = GameState::Boss;
        DisableCursor();
    }
}

void Game::update(float dt)
{
    // Musique : ost en partie (et dans le menu pause), musique de menu partout ailleurs
    bool fromPause = (state == GameState::Settings || state == GameState::Controls) && returnState == GameState::Paused;
    bool inGame = state == GameState::Playing || state == GameState::Boss || state == GameState::Paused
               || state == GameState::LevelComplete || fromPause;
    updateMusic(inGame ? MUSIC_GAME : MUSIC_MENU, dt);   // avant le plafonnement : vrai temps ecoule

    if (dt > 0.1f) dt = 0.1f;   // pas de tunnel a travers les murs apres un lag
    camera.fovy = settings().fov;
    if (state != GameState::Paused) updateFx(dt);   // en pause, tout est fige

    if (IsKeyPressed(KEY_F11)) {
        settings().fullscreen = !settings().fullscreen;
        applySettings();
        saveSettings();
    }

    // Transition vers le niveau suivant : le niveau change au pic du glitch, menu fige avant
    updateScreenGlitch(dt);
    if (nextLevelPending) {
        if (!screenGlitchPeakReached()) return;
        nextLevelPending = false;
        goToNextLevel();
        playGlitchSfx(GLITCH_SFX_4, 1.3f);   // le nouveau niveau se recompose
    }

    switch (state) {
    case GameState::Playing:
        updatePlaying(dt);
        return;

    case GameState::Boss:
        updatePlayer(world, dt, camYaw, camUp < 0);
        updateCamera(dt);
        bossUpdate(world, dt);
        if (bossDone()) {
            playSfx(SFX_WIN);
            openMenu(GameState::Victory);
        }
        return;

    default: {
        // Tous les menus
        // Camera qui tourne : menu principal et ses sous-menus seulement (returnState peut etre ancien)
        bool sub = state == GameState::Settings || state == GameState::Controls || state == GameState::LevelSelect;
        bool background = state == GameState::MainMenu || (sub && returnState == GameState::MainMenu);
        if (state != GameState::Paused && background) orbitCamera(dt);
        int id = menu.update();
        if (menu.changed()) applySettings();
        if (id != Menu::kNone) handleMenu(id);
        return;
    }
    }
}

void Game::drawOverlay(Color bg)
{
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), bg);
}

void Game::drawControlsText(int y)
{
    drawCentered("Nuit du 24. Le serveur du Pere Noel plante de plus en plus.", y, 22, LIGHTGRAY);
    drawCentered("Dans chaque piece, livre un cadeau dans chaque cheminee avant le crash.", y + 32, 22, GOLD);
    drawCentered("Ramasse un cadeau (fleche jaune), pose-le dans une cheminee (fleche rouge).", y + 62, 20, GOLD);
    drawCentered("A chaque niveau termine, le serveur plante un peu plus : tu gagnes un bug a utiliser.", y + 100, 20, LIGHTGRAY);
    drawCentered("Les bugs se cumulent et les pieces deviennent plus vicieuses. Tomber dans le vide ramene au depart.", y + 126, 20, LIGHTGRAY);
    const char* lines[] = {
        "ZQSD / fleches : se deplacer",   "Souris : camera",
        "Espace : sauter",                "E : ramasser / livrer",
        "1 - 8 : activer / couper un bug","R : recommencer le niveau",
        "Echap / P : pause",              "F11 : plein ecran",
    };
    int x0 = GetScreenWidth() / 2 - 300;
    for (int i = 0; i < 8; ++i)
        DrawText(lines[i], x0 + (i % 2) * 330, y + 176 + (i / 2) * 30, 20, SKYBLUE);
}

void Game::drawLevelCompleteText(int y)
{
    bool last = level + 1 >= levelCount();
    drawCentered(TextFormat("NIVEAU %d TERMINE", level), y, 56, RAYWHITE);
    if (last) {
        drawCentered("Le serveur central ne repond plus...", y + 90, 26, LIGHTGRAY);
        drawCentered("Un ecran bleu geant bloque la tournee du Pere Noel.", y + 126, 26, LIGHTGRAY);
        return;
    }
    int unlocked = levelInfo(level + 1).bugs - 1;   // bug debloque pour le niveau suivant
    drawCentered("*** STOP 0x0000002A : SANTA_SERVER_EXCEPTION ***", y + 80, 22, LIGHTGRAY);
    if (unlocked >= 0 && unlocked < (int)glitches.size()) {
        const Glitch* g = glitches[unlocked].get();
        drawCentered("NOUVEAU BUG DEBLOQUE", y + 124, 28, GOLD);
        drawCentered(TextFormat("[%d] %s", unlocked + 1, g->name()), y + 162, 36, RAYWHITE);
        drawCentered(g->description(), y + 206, 24, SKYBLUE);
        drawCentered(TextFormat("Appuie sur %d pour l'activer ou le couper, quand tu veux.", unlocked + 1), y + 240, 20, LIGHTGRAY);
    }
}

void Game::drawMenuScreen()
{
    int h = GetScreenHeight();
    switch (state) {
    case GameState::MainMenu:
        drawOverlay({ 10, 20, 40, 170 });
        drawCentered("MERRY CRASH MASS", h / 2 - 260, 72, RAYWHITE);
        drawCentered("Le serveur du Pere Noel plante. Sers-toi de ses bugs.", h / 2 - 170, 22, GOLD);
        menu.draw(h / 2 - 110);
        break;
    case GameState::LevelSelect:
        drawOverlay({ 10, 20, 40, 200 });
        drawCentered("CHOISIR UN NIVEAU", h / 2 - 250, 48, RAYWHITE);
        menu.draw(h / 2 - 170);
        break;
    case GameState::Settings:
        drawOverlay({ 10, 20, 40, 200 });
        drawCentered("PARAMETRES", h / 2 - 280, 48, RAYWHITE);
        menu.draw(h / 2 - 210);
        break;
    case GameState::Controls:
        drawOverlay({ 10, 20, 40, 220 });
        drawCentered("COMMENT JOUER", h / 2 - 280, 48, RAYWHITE);
        drawControlsText(h / 2 - 200);
        menu.draw(h / 2 + 130);
        break;
    case GameState::Paused:
        drawOverlay({ 0, 0, 0, 160 });
        drawCentered("PAUSE", h / 2 - 260, 56, RAYWHITE);
        drawCentered(TextFormat("Niveau %d : %s", level, levelInfo(level).name), h / 2 - 190, 22, GOLD);
        menu.draw(h / 2 - 140);
        break;
    case GameState::LevelComplete:
        drawOverlay({ 0, 0, 110, 235 });   // ecran bleu
        drawLevelCompleteText(h / 2 - 250);
        menu.draw(h / 2 + 60);
        break;
    case GameState::Defeat:
        drawOverlay({ 120, 20, 20, 220 });
        drawCentered("CRASH TOTAL", h / 2 - 160, 64, RAYWHITE);
        drawCentered("Le chrono est ecoule.", h / 2 - 80, 24, LIGHTGRAY);
        menu.draw(h / 2 - 20);
        break;
    case GameState::Victory:
        drawOverlay({ 20, 90, 40, 220 });
        drawCentered("NOEL EST SAUVE", h / 2 - 160, 64, RAYWHITE);
        drawCentered("Le serveur redemarre. Joyeux Noel !", h / 2 - 80, 24, LIGHTGRAY);
        menu.draw(h / 2 - 20);
        break;
    default:
        break;
    }
}

void Game::drawGlitchPanel()
{
    const int x = GetScreenWidth() - kPanelWidth - 10, y0 = 10;
    const int rowH = 46;
    const int gaugeH = 34;   // jauge de surchauffe sous la liste
    int h = 46 + rowH * (int)glitches.size() + gaugeH + 26;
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
        const char* tag = g->instant() ? "INSTANT" : on ? "ON" : "OFF";
        DrawText(tag, x + kPanelWidth - 12 - MeasureText(tag, 14), y + 2, 14, g->instant() ? GOLD : on ? c : DARKGRAY);
    }
    // Jauge de surchauffe : verte, orange, puis rouge qui clignote avant la coupure
    int gy = y0 + 42 + rowH * (int)glitches.size();
    bool warn = heat >= kHeatWarning;
    bool blink = warn && std::fmod((float)GetTime(), 0.4f) < 0.2f;
    Color gc = heat < 0.5f ? Color{ 80, 200, 110, 255 } : warn ? Color{ 255, 60, 50, 255 } : Color{ 255, 170, 40, 255 };
    int n = (int)active.size();
    DrawText(TextFormat("CHARGE SERVEUR %3.0f%%", heat * 100.f), x + 12, gy, 14, blink ? WHITE : gc);
    const char* rate = n >= 2 ? TextFormat("+%.0f%%/s", (n - 1) * kHeatPerExtraBug * 100.f) : "1 bug : gratuit";
    DrawText(rate, x + kPanelWidth - 12 - MeasureText(rate, 14), gy, 14, n >= 2 ? gc : GRAY);
    DrawRectangle(x + 12, gy + 18, kPanelWidth - 24, 8, { 30, 30, 50, 255 });
    DrawRectangle(x + 12, gy + 18, (int)((kPanelWidth - 24) * heat), 8, blink ? WHITE : gc);
    DrawText(available > 0 ? TextFormat("Touches 1-%d : activer / couper", (int)glitches.size()) : "Aucun bug... pour l'instant",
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

void Game::drawPlayingHud(bool banner)
{
    drawHUD(world);
    int h = GetScreenHeight();
    const char* goal = world.carryingGift
        ? "Livre le cadeau dans une cheminee (fleche rouge)"
        : "Ramasse un cadeau (fleche jaune)";
    DrawRectangle(0, h - 70, GetScreenWidth(), 70, { 0, 0, 0, 140 });
    drawCentered(goal, h - 60, 24, world.carryingGift ? RED : GOLD);
    drawCentered(TextFormat("Niveau %d / %d  -  Cheminees : %d / %d  -  Echap : pause", level, levelCount() - 1,
                            chimneysDelivered(world), chimneyCount(world)), h - 30, 20, RAYWHITE);
    if (canPickup(world)) drawCentered("[E] Ramasser", h - 120, 30, RAYWHITE);
    if (canDeliver(world)) drawCentered("[E] Livrer", h - 120, 30, RAYWHITE);
    drawGlitchPanel();
    if (banner) drawBanner();
}

void Game::drawScene(const Camera3D& cam)
{
    ClearBackground({ 20, 24, 40, 255 });
    BeginMode3D(cam);
    drawLevel(world, cam);
    if (state == GameState::Playing || state == GameState::Paused || state == GameState::Boss) drawPlayer(world, cam);
    if (state == GameState::Playing) drawMarkers(world);
    for (Glitch* g : active) g->draw(world);
    if (state == GameState::Playing)   // apercu des glitchs instantanes (ex. ou ramene le retour en arriere)
        for (int i = 0; i < bugsAvailable(); ++i)
            if (glitches[i]->instant()) glitches[i]->draw(world);
    EndMode3D();
}

// Scene rendue dans sceneTarget, redessinee en bandes decalees, couleurs separees, lignes de balayage
void Game::drawGlitchedScene(float g)
{
    const Texture2D& tex = sceneTarget.texture;
    const float W = (float)tex.width, H = (float)tex.height;
    const int seed = (int)(GetTime() * kGlitchRate);
    ClearBackground(BLACK);   // visible dans l'espace laisse par une bande decalee

    // Bandes horizontales, certaines decalees (la texture d'un rendu est a l'envers : hauteur negative)
    float y = 0.f;
    for (int i = 0; y < H; ++i) {
        float bh = std::min(H - y, H * (0.04f + 0.14f * hash01(seed * 31 + i * 7)));
        bool shifted = hash01(seed * 17 + i * 13 + 5) > 0.55f;
        float dx = shifted ? (hash01(seed * 7 + i * 3 + 1) - 0.5f) * 2.f * g * kGlitchMaxShift : 0.f;
        DrawTextureRec(tex, { 0.f, H - y - bh, W, -bh }, { dx, y }, WHITE);
        y += bh;
    }
    // Separation des couleurs (rouge d'un cote, bleu de l'autre)
    if (g > 0.25f) {
        float k = g * 6.f;
        unsigned char a = (unsigned char)(90.f * g);
        BeginBlendMode(BLEND_ADDITIVE);
        DrawTextureRec(tex, { 0.f, 0.f, W, -H }, { k, 0.f }, { 255, 0, 0, a });
        DrawTextureRec(tex, { 0.f, 0.f, W, -H }, { -k, 0.f }, { 0, 60, 255, a });
        EndBlendMode();
    }
    // Lignes de balayage et quelques blocs de couleur (pixels morts)
    for (int ly = 0; ly < (int)H; ly += 3) DrawRectangle(0, ly, (int)W, 1, { 0, 0, 0, (unsigned char)(60.f * g) });
    int blocks = (int)(g * 10.f);
    for (int i = 0; i < blocks; ++i) {
        Color c = ColorAlpha(bugColor((size_t)(hash01(seed * 5 + i) * 8.f)), 0.5f * g);
        DrawRectangle((int)(hash01(seed * 11 + i * 3) * W), (int)(hash01(seed * 13 + i * 5) * H),
                      (int)(20.f + 120.f * hash01(seed * 3 + i)), (int)(4.f + 14.f * hash01(seed * 19 + i)), c);
    }
}

void Game::draw()
{
    BeginDrawing();
    const bool fx = settings().screenFx;
    const bool transition = screenGlitchActive();   // gros glitch : toute la frame passe par l'effet
    if (transition) beginScreenGlitch();

    // Camera de rendu : secousse (translation) et champ de vision elargi, sans toucher a la camera suivie
    Camera3D cam = camera;
    cam.fovy = camera.fovy + fxFov;
    if (fx && fxShake > 0.001f) {
        float t = (float)GetTime();
        Vector3 o = { fxShake * std::sin(t * 53.f), fxShake * std::sin(t * 61.f + 1.f), fxShake * std::sin(t * 47.f + 2.f) };
        cam.position = { cam.position.x + o.x, cam.position.y + o.y, cam.position.z + o.z };
        cam.target = { cam.target.x + o.x, cam.target.y + o.y, cam.target.z + o.z };
    }

    float g = fx && !transition ? glitchAmount() : 0.f;   // pas de rendu dans une texture imbrique
    if (g > 0.01f) {
        int w = GetScreenWidth(), h = GetScreenHeight();
        if (sceneTarget.id == 0 || sceneTarget.texture.width != w || sceneTarget.texture.height != h) {
            if (sceneTarget.id != 0) UnloadRenderTexture(sceneTarget);
            sceneTarget = LoadRenderTexture(w, h);
        }
        BeginTextureMode(sceneTarget);
        drawScene(cam);
        EndTextureMode();
        drawGlitchedScene(g);
    } else {
        drawScene(cam);   // rendu direct (garde l'anticrenelage MSAA)
    }
    if (fx && fxFlash > 0.01f) DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), ColorAlpha(fxFlashColor, fxFlash));

    switch (state) {
    case GameState::Playing: drawPlayingHud(); break;
    case GameState::Boss:
        bossDraw(world);
        drawHUD(world);
        break;
    case GameState::Paused:
        drawPlayingHud(false);
        drawMenuScreen();
        break;
    default: drawMenuScreen(); break;
    }
    if (settings().showFps) DrawFPS(10, GetScreenHeight() - 100);
    if (transition) endScreenGlitch();
    EndDrawing();
}
