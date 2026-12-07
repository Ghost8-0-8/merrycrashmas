#include "core/game.hpp"
#include "core/particles.hpp"
#include "core/settings.hpp"
#include "glitches/registry.hpp"
#include "glitches/screen_glitch.hpp"
#include "level/level.hpp"
#include "player/player.hpp"
#include "ui/ui.hpp"
#include "boss/boss.hpp"
#include "rlgl.h"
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
// Finale, phase 2 (cheminees livrees) : la surchauffe devient la victoire, la charge monte deux fois plus vite
constexpr float kCrashPhaseHeat = 2.f;        // 2 bugs : 6 s, 3 bugs : 3 s
const char* const kCrashPhaseHint = "Allume plusieurs bugs en meme temps : a 100 % de charge, le serveur plante pour de bon.";

// --- Retours visuels ---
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
constexpr float kCamHeightSmoothing = 8.f;    // la camera suit les sauts avec un peu de retard

// --- Effets ---
constexpr float kShakeDecay = 1.8f;           // par seconde
constexpr float kShakeAmplitude = 0.45f;      // m au maximum
constexpr int kSnowFlakes = 260;
constexpr float kPopupDuration = 1.3f;
constexpr float kRewindFx = 0.55f;            // s d'effet "cassette rembobinee" apres un retour en arriere
constexpr float kHitStop = 0.07f;             // s de pause a chaque livraison
constexpr float kCompleteDelay = 1.1f;        // s de crash anime avant l'ecran bleu
constexpr float kTrailSeconds = 3.6f;
constexpr float kHintDelay = 60.f;            // s sans livraison avant l'indice (mode histoire)
constexpr float kTensionTime = 10.f;          // s restantes : le chrono s'affole
constexpr float kNewBugBlink = 6.f;           // s de clignotement du bug tout juste debloque
constexpr float kFixedStep = 1.f / 120.f;     // pas de physique
constexpr float kSnapDistance = 1.5f;         // au-dela (teleportation), pas d'interpolation

// --- Camera (suite) ---
constexpr float kCamPullIn = 25.f;            // un mur passe devant : la camera se rapproche vite
constexpr float kCamEaseOut = 3.f;            // ... et revient doucement
constexpr float kFallZoomMax = 1.5f;          // m de recul en chute rapide

Vector3 toV(Vec3 v) { return { v.x, v.y, v.z }; }

// "Niveau 3" dans le tutoriel, "Histoire 2" ensuite, "Finale" pour l'ecran bleu (majuscules pour les titres)
const char* levelLabel(int index, bool upper = false)
{
    if (levelInfo(index).finale) return upper ? "FINALE" : "Finale";
    if (index < firstStoryLevel()) return TextFormat(upper ? "NIVEAU %d" : "Niveau %d", index);
    return TextFormat(upper ? "HISTOIRE %d" : "Histoire %d", index - firstStoryLevel() + 1);
}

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

// --- Reperes : ou aller ---
const Color kGiftColor = { 255, 200, 40, 255 };
const Color kChimneyColor = { 255, 70, 50, 255 };

// Objectifs du moment : cadeaux visibles (mains vides) ou cheminees a livrer (cadeau en main) ;
// plus rien une fois tout livre (phase 2 de la finale : il ne reste qu'a faire planter le serveur)
std::vector<const Entity*> objectives(const World& w)
{
    std::vector<const Entity*> v;
    int total = chimneyCount(w);
    if (total > 0 && chimneysDelivered(w) == total) return v;
    for (const Entity& e : w.entities) {
        if (!e.visible) continue;
        if (!w.carryingGift && e.kind == Kind::Gift) v.push_back(&e);
        if (w.carryingGift && e.kind == Kind::Chimney && !e.used) v.push_back(&e);
    }
    return v;
}

float dist3(Vec3 a, Vec3 b)
{
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
}

const Entity* nearestObjective(const World& w)
{
    const Entity* best = nullptr;
    float bd = 1e9f;
    for (const Entity* e : objectives(w)) {
        float d = dist3(e->pos, w.player.pos);
        if (d < bd) { bd = d; best = e; }
    }
    return best;
}

// Point ou viser sur un objectif : dessus du cadeau, ouverture de la cheminee
Vector3 objectiveAnchor(const Entity& e, float& dir)
{
    dir = e.kind == Kind::Chimney && isCeilingMounted(e) ? -1.f : 1.f;   // cheminee au plafond : par dessous
    return { e.pos.x, e.pos.y + dir * e.size.y / 2, e.pos.z };
}

// Fleche 3D qui flotte, pulse et brille au-dessus d'une cible
void drawArrow(Vector3 at, float dir, Color c, float phase, bool nearest)
{
    float t = (float)GetTime();
    float bob = std::sin(t * 4.f + phase) * 0.15f;
    float k = (nearest ? 1.15f : 0.85f) * (1.f + 0.08f * std::sin(t * 6.f + phase));
    Vector3 tip = { at.x, at.y + dir * (0.55f + bob), at.z };
    Vector3 base = { at.x, at.y + dir * (0.55f + bob + 0.6f * k), at.z };
    Vector3 tail = { base.x, base.y + dir * 0.55f * k, base.z };
    DrawCylinderEx(base, tip, 0.32f * k, 0.f, 12, c);
    DrawCylinderEx(tail, base, 0.11f * k, 0.11f * k, 8, c);
    DrawCylinderWiresEx(base, tip, 0.32f * k, 0.f, 12, ColorBrightness(c, -0.35f));
    // Halo lumineux autour de la pointe : transparent, n'ecrit pas la profondeur (ne cache pas la fleche)
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ADDITIVE);
    Vector3 mid = { (base.x + tip.x) / 2, (base.y + tip.y) / 2, (base.z + tip.z) / 2 };
    DrawSphereEx(mid, 0.45f * k, 8, 10, ColorAlpha(c, nearest ? 0.12f : 0.06f));
    rlDrawRenderBatchActive();
    EndBlendMode();
    rlEnableDepthMask();
}

// Anneaux qui s'elargissent et s'effacent autour d'une cible (cote "sol" de la cible)
void drawRings(Vector3 at, float radius, Color c, float phase)
{
    float t = (float)GetTime();
    for (int i = 0; i < 2; ++i) {
        float p = std::fmod(t * 0.8f + phase + i * 0.5f, 1.f);
        DrawCircle3D({ at.x, at.y + 0.03f, at.z }, radius * (0.6f + 0.8f * p), { 1.f, 0.f, 0.f }, 90.f,
                     ColorAlpha(c, 0.8f * (1.f - p)));
    }
}

void drawMarkers(const World& w)
{
    const Entity* nearest = nearestObjective(w);
    for (const Entity* e : objectives(w)) {
        float dir;
        Vector3 top = objectiveAnchor(*e, dir);
        float phase = e->pos.x * 1.3f + e->pos.z * 0.7f;
        bool isNearest = e == nearest;
        if (e->kind == Kind::Gift) {
            drawArrow(top, 1.f, kGiftColor, phase, isNearest);
            drawRings({ e->pos.x, e->pos.y - e->size.y / 2, e->pos.z }, 0.6f, kGiftColor, phase);
        } else {
            drawArrow(top, dir, kChimneyColor, phase, isNearest);
            drawRings(top, std::max(e->size.x, e->size.z) * 0.6f, kChimneyColor, phase);
            // Colonne de lumiere qui s'estompe vers le haut, pour reperer les cheminees de loin
            rlDrawRenderBatchActive();
            rlDisableDepthMask();
            BeginBlendMode(BLEND_ADDITIVE);
            for (int i = 0; i < 4; ++i) {
                Vector3 a0 = { top.x, top.y + dir * (1.6f + i * 1.6f), top.z };
                Vector3 a1 = { top.x, top.y + dir * (1.6f + (i + 1) * 1.6f), top.z };
                DrawCylinderEx(a0, a1, 0.35f, 0.35f, 10, ColorAlpha(kChimneyColor, (isNearest ? 0.22f : 0.12f) * (1.f - i / 4.f)));
            }
            rlDrawRenderBatchActive();
            EndBlendMode();
            rlEnableDepthMask();
        }
    }
}

// Fleche plate au sol, autour des pieds du lutin, vers l'objectif le plus proche
void drawGuide(const World& w)
{
    const Entity* target = nearestObjective(w);
    if (!target) return;
    const Entity& p = w.player;
    float dx = target->pos.x - p.pos.x, dz = target->pos.z - p.pos.z;
    float d = std::sqrt(dx * dx + dz * dz);
    if (d < 2.5f) return;   // deja tout pres : les fleches au-dessus suffisent
    dx /= d; dz /= d;
    float up = w.gravity >= 0 ? 1.f : -1.f;
    float scale = p.size.y / 1.2f;
    float y = p.pos.y - up * (p.size.y / 2 - 0.04f);
    float t = (float)GetTime();
    float r0 = (0.75f + 0.08f * std::sin(t * 5.f)) * scale;
    Color c = target->kind == Kind::Gift ? kGiftColor : kChimneyColor;
    float px = -dz, pz = dx;   // perpendiculaire
    // Trois chevrons qui s'allument l'un apres l'autre vers la cible
    for (int i = 0; i < 3; ++i) {
        float r = r0 + i * 0.32f * scale;
        float a = 0.35f + 0.65f * (0.5f + 0.5f * std::sin(t * 7.f - i * 1.2f));
        Vector3 tip = { p.pos.x + dx * (r + 0.3f * scale), y, p.pos.z + dz * (r + 0.3f * scale) };
        Vector3 l = { p.pos.x + dx * r + px * 0.28f * scale, y, p.pos.z + dz * r + pz * 0.28f * scale };
        Vector3 rr = { p.pos.x + dx * r - px * 0.28f * scale, y, p.pos.z + dz * r - pz * 0.28f * scale };
        Vector3 notch = { p.pos.x + dx * (r + 0.12f * scale), y, p.pos.z + dz * (r + 0.12f * scale) };
        Color ci = ColorAlpha(c, a);
        // Deux faces (visible de dessus comme de dessous, gravite inversee)
        DrawTriangle3D(tip, l, notch, ci); DrawTriangle3D(tip, notch, l, ci);
        DrawTriangle3D(tip, notch, rr, ci); DrawTriangle3D(tip, rr, notch, ci);
    }
}

void drawCentered(const char* text, int y, int size, Color c)
{
    DrawText(text, (GetScreenWidth() - MeasureText(text, size)) / 2, y, size, c);
}

// --- Credits ---
struct Author { const char* name; const char* url; };
const Author kAuthors[] = {
    { "Elisa Huang", "https://github.com/Ghost8-0-8" },
    { "Ryad Younes", "https://github.com/CrOwOleyy" },
    { "Adam Benzidane", "https://github.com/quidam213" },
};
constexpr int kAuthorCount = sizeof(kAuthors) / sizeof(kAuthors[0]);
constexpr int kCreditW = 520, kCreditH = 64, kCreditGap = 80;   // cartes des auteurs (px)
constexpr float kCreditStagger = 0.12f;                          // s entre deux noms qui apparaissent

Rectangle creditRect(int i, int y)
{
    return { (GetScreenWidth() - kCreditW) / 2.f, (float)(y + i * kCreditGap), (float)kCreditW, (float)kCreditH };
}

// --- Progression : etoiles, records, chrono ---
constexpr float kRestartHold = 0.6f;          // s de R maintenu pour recommencer (R est a cote de E)
constexpr float kTimeWarning = 30.f;          // s restantes : bandeau d'alerte (une fois par niveau)
constexpr float kExtendTime = 60.f;           // s rendues par "Continuer" apres un chrono ecoule
constexpr float kStarDelay = 0.3f, kStarStagger = 0.25f, kStarPop = 0.2f;   // apparition des etoiles (s)
const Color kStarGold = { 255, 205, 50, 255 };
const Color kStarOff = { 120, 130, 160, 255 };

// "1:12.4" (minutes, secondes, dixiemes), ou "1:12"
std::string formatTime(float s, bool tenths = true)
{
    // Sans dixiemes : tronque, comme un chrono ; borne (nan -> 0) pour ne jamais deborder d'un int
    int d = (int)(std::min(std::max(0.f, s), 1e6f) * 10.f + (tenths ? 0.5f : 0.f));
    if (!tenths) return TextFormat("%d:%02d", d / 600, d / 10 % 60);
    return TextFormat("%d:%02d.%d", d / 600, d / 10 % 60, d % 10);
}

// Etoile a 5 branches (la police n'a pas de glyphe etoile) : pleine, ou contour seul
void drawStar(Vector2 c, float r, Color col, bool filled = true)
{
    Vector2 v[10];
    for (int i = 0; i < 10; ++i) {
        float a = -PI / 2.f + i * PI / 5.f, k = i % 2 ? 0.45f * r : r;
        v[i] = { c.x + std::cos(a) * k, c.y + std::sin(a) * k };
    }
    for (int i = 0; i < 10; ++i) {
        const Vector2& a = v[i];
        const Vector2& b = v[(i + 1) % 10];
        if (filled) DrawTriangle(c, b, a, col);   // sommets dans le sens anti-horaire a l'ecran
        else DrawLineEx(a, b, std::max(1.5f, r * 0.12f), col);
    }
}

// Texte coupe en lignes de largeur maxW au plus ; renvoie la hauteur occupee
int drawWrapped(const char* text, int x, int y, int maxW, int size, Color c)
{
    std::string line, word;
    int lines = 0;
    auto flush = [&]() {
        if (line.empty()) return;
        DrawText(line.c_str(), x, y + lines * (size + 6), size, c);
        ++lines;
        line.clear();
    };
    for (const char* p = text;; ++p) {
        if (*p && *p != ' ') { word += *p; continue; }
        if (!word.empty()) {
            std::string next = line.empty() ? word : line + " " + word;
            if (!line.empty() && MeasureText(next.c_str(), size) > maxW) { flush(); next = word; }
            line = next;
            word.clear();
        }
        if (!*p) break;
    }
    flush();
    return lines * (size + 6);
}

// Position dans le menu Choisir un niveau : en-tete TUTORIEL, niveaux, en-tete MODE HISTOIRE, histoires
int levelSelectRow(int index) { return index + 1 + (index >= firstStoryLevel() ? 1 : 0); }

// Petit cadenas (niveau verrouille)
void drawLock(int x, int y, Color c)
{
    DrawRing({ (float)x + 7.f, (float)y + 7.f }, 3.5f, 5.5f, 180.f, 360.f, 12, c);
    DrawRectangle(x, y + 7, 14, 11, c);
    DrawRectangle(x + 6, y + 10, 2, 4, { 0, 0, 0, 160 });
}

// Identifiants des boutons de menu
enum MenuId {
    ID_CONTINUE, ID_NEW_GAME, ID_LEVEL_SELECT, ID_SETTINGS, ID_CONTROLS, ID_CREDITS, ID_QUIT,
    ID_RESUME, ID_RESTART, ID_MAIN_MENU, ID_NEXT_LEVEL, ID_BACK,
    ID_REPLAY, ID_EXTEND, ID_HINT,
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
    crashPhase = false;
    fxGlitch = fxFov = 0.f;
    lastGravitySign = 1.f;
    world = World{};
    world.stability = (float)index / levelCount();
    buildLevel(world, index);
    resetPlayerMotion();
    particles().clear();
    particles().setSnow(toV(world.boundsMin), toV(world.boundsMax), kSnowFlakes);
    shake = flash = popupTime = rewindTime = 0.f;
    camTargetY = world.player.pos.y + kCamTargetHeight;
    spawnFx();
    bannerTitle = TextFormat("%s : %s", levelLabel(index, true), levelInfo(index).name);
    bannerText = levelInfo(index).intro;
    bannerTime = kIntroBannerDuration;
    camYaw = 1.5708f;   // les niveaux se lisent de gauche (depart) a droite
    camUp = 1.f;
    camRoll = 0.f;
    hitStop = completeDelay = playTime = stuckTime = 0.f;
    crashes = bugUses = runStars = 0;
    skipped = newRecord = timeWarned = hintShown = false;
    restartHold = 0.f;
    trail.clear();
    for (float& v : panelPulse) v = 0.f;
    // Le bug du niveau clignote s'il vient d'etre debloque (pas dans le mode histoire)
    newBugTime = index > 0 && levelInfo(index).bugs > levelInfo(index - 1).bugs ? kNewBugBlink : 0.f;
    accumulator = 0.f;
    renderAlpha = 1.f;
    pendingInput = PlayerInput{};
    camDist = kCamDistance;
    fallZoom = 0.f;
    savePrevPositions();
    camera.position = { world.player.pos.x - kCamDistance, world.player.pos.y + 4.f, world.player.pos.z };
    if (index > settings().maxLevelReached && !juryMode) {   // mode jury : la sauvegarde n'est pas touchee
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
    if (index < sizeof(panelPulse) / sizeof(panelPulse[0])) panelPulse[index] = 1.f;
    if ((int)index == levelInfo(level).bugs - 1) newBugTime = 0.f;   // essaye : plus besoin de clignoter
    // Bug pas encore debloque (un bug deja actif reste coupable, ex. apres avoir quitte le debug F6)
    if ((int)index >= bugsAvailable() && !isActive(g)) return;
    if (g->instant()) {
        Entity saved = world.player;
        Vector3 from = toV(world.player.pos);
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
        ++bugUses;
        rollbackTrailFx();
        rewindTime = kRewindFx;
        fxFov = -10.f;   // la vue se resserre puis revient : on est aspire en arriere
        glitchFx(from, { 120, 200, 255, 255 }, { 40, 80, 255, 255 });
        glitchFx(toV(world.player.pos), { 120, 200, 255, 255 }, { 255, 255, 255, 255 });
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
        glitchFx(toV(world.player.pos), { 120, 120, 140, 255 }, { 200, 200, 220, 255 });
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
        glitchFx(toV(world.player.pos), { 0, 255, 255, 255 }, { 255, 0, 255, 255 });
        active.push_back(g);
        ++bugUses;
        world.activeGlitches.push_back(g->name());
        feedback(0.12f, 0.35f, bugColor(index), 0.25f);
        playSfx(SFX_GLITCH);
        TraceLog(LOG_INFO, "GLITCH start : %s", g->name());
    }
}

void Game::updateHeat(float dt)
{
    int n = (int)active.size();   // les bugs instantanes (retour en arriere) ne restent pas actifs
    if (n >= 2) heat += (n - 1) * kHeatPerExtraBug * (crashPhase ? kCrashPhaseHeat : 1.f) * dt;
    else heat -= (n == 1 ? kCoolOneBug : kCoolNoBug) * dt;
    heat = std::clamp(heat, 0.f, 1.f);
    if (heat < 1.f) return;
    if (crashPhase) {
        // Finale : le serveur plante pour de bon, c'est gagne (crash anime, ecran bleu de fin)
        TraceLog(LOG_INFO, "GAME finale : le serveur plante");
        completeLevel();
        Burst sparks;   // geyser de confettis vers le haut (pas dans la camera)
        sparks.count = 220; sparks.rainbow = true; sparks.speed = 12.f; sparks.spread = 0.5f; sparks.size = 0.14f;
        sparks.life = 3.f; sparks.gravity = 5.f; sparks.drag = 1.f; sparks.jitter = 1.5f;
        particles().burst(toV(world.player.pos), sparks);
        feedback(0.5f, 1.f, { 60, 120, 255, 255 }, 0.6f);
        return;
    }
    // Surchauffe : le serveur coupe tous les bugs et renvoie le lutin au depart
    stopAllGlitches();
    heat = 0.f;
    crash("CPU OVERHEAT", "Trop de bugs en meme temps : tout est coupe, retour au depart");
    feedback(0.4f, 1.f, kCrashColor, 0.45f);   // plus fort qu'un plantage ordinaire
    TraceLog(LOG_INFO, "GLITCH surchauffe : tous les bugs coupes");
}

void Game::completeLevel()
{
    // Toutes les cheminees livrees (ou serveur plante en finale) : confettis, bugs coupes, etoiles
    // et record, puis crash anime avant l'ecran bleu de fin (updatePlaying)
    Burst confetti;
    confetti.count = 160; confetti.rainbow = true; confetti.speed = 9.f; confetti.size = 0.12f;
    confetti.life = 2.5f; confetti.gravity = 6.f; confetti.drag = 1.f; confetti.jitter = 1.f;
    particles().burst(toV(world.player.pos), confetti);
    stopAllGlitches();
    playSfx(SFX_WIN);
    finishRun();   // etoiles, record, niveau suivant debloque
    hitStop = 0.f;
    completeDelay = kCompleteDelay;
    feedback(0.1f, 0.f, WHITE, 0.5f);
}

void Game::crash(const char* title, const char* text)
{
    // Chute, piege ou surchauffe : retour au depart (le cadeau porte retourne sur la pile), une etoile perdue
    ++crashes;
    respawnPlayer(world);
    resetPlayerMotion();
    spawnFx();
    trail.clear();
    playSfx(SFX_CRASH);
    showBanner(title, text);
}

void Game::showBanner(const char* title, const char* text, bool alarm)
{
    bannerTitle = title;
    bannerText = text;
    bannerTime = kFallBannerDuration;
    // Plantage (chute, piege, bug refuse) : flash rouge et parasites ; simple avertissement : rien
    if (alarm) feedback(0.25f, 0.6f, kCrashColor, 0.35f);
}

void Game::finishRun()
{
    // Etoiles : niveau fini, temps <= objectif, aucun plantage. F5 (niveau passe) : rien
    runStars = skipped ? 0 : 1 + (playTime <= levelPar(level) ? 1 : 0) + (crashes == 0 ? 1 : 0);
    prevBest = bestTime(level);
    newRecord = !skipped && (prevBest <= 0.f || playTime < prevBest);
    bool slot = level >= 0 && level < Settings::kMaxSavedLevels;
    if (slot && !skipped) {   // records de la session : comptent aussi en mode jury (ecran de victoire)
        sessionStars[level] = std::max(sessionStars[level], runStars);
        if (sessionBest[level] <= 0.f || playTime < sessionBest[level]) sessionBest[level] = playTime;
    }
    if (juryMode) return;   // soutenance : la sauvegarde n'est pas touchee
    Settings& st = settings();
    bool save = false;
    if (level + 1 < levelCount() && level + 1 > st.maxLevelReached) {
        st.maxLevelReached = level + 1;   // le niveau suivant est debloque
        save = true;
    }
    if (slot && !skipped) {
        if (st.bestTime[level] <= 0.f || playTime < st.bestTime[level]) { st.bestTime[level] = playTime; save = true; }
        if (runStars > st.stars[level]) { st.stars[level] = runStars; save = true; }
    }
    if (save) saveSettings();
}

int Game::bestStars(int index) const
{
    if (index < 0 || index >= Settings::kMaxSavedLevels) return 0;
    return std::max(settings().stars[index], sessionStars[index]);
}

float Game::bestTime(int index) const
{
    if (index < 0 || index >= Settings::kMaxSavedLevels) return 0.f;
    float a = settings().bestTime[index], b = sessionBest[index];
    if (a <= 0.f) return b;
    return b > 0.f ? std::min(a, b) : a;
}

void Game::feedback(float shakeMeters, float glitch, Color color, float flashAlpha)
{
    // Secousse donnee en metres : convertie en intensite (amplitude = shake^2 * kShakeAmplitude)
    shake = std::max(shake, std::min(1.f, std::sqrt(shakeMeters / kShakeAmplitude)));
    fxGlitch = std::max(fxGlitch, glitch);
    if (flashAlpha >= flash) {
        flash = flashAlpha;
        flashColor = color;
    }
}

void Game::updateFx(float dt)
{
    fxFov *= std::exp(-kFovDecay * dt);
    fxGlitch = std::max(0.f, fxGlitch - kGlitchDecay * dt);
    flash = std::max(0.f, flash - kFlashDecay * dt);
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

void Game::updateCamera(float dt, Vec3 p)
{
    // Camera retournee quand la gravite est inversee
    float targetRoll = world.gravity >= 0 ? 0.f : PI;
    camRoll += (targetRoll - camRoll) * (1.f - std::exp(-6.f * dt));
    camUp = std::cos(camRoll);
    float up = camUp >= 0 ? 1.f : -1.f;

    const Settings& st = settings();
    Vector2 md = captureMode ? Vector2{ 0.f, 0.f } : GetMouseDelta();
    float sens = kMouseSensitivity * st.mouseSensitivity;
    camYaw -= md.x * sens * up;
    camPitch += md.y * sens * (st.invertY ? -1.f : 1.f);
    camPitch = std::clamp(camPitch, -0.2f, 1.2f);

    // Camera rapprochee quand le lutin est miniature
    float scale = std::clamp(world.player.size.y / 1.2f, 0.3f, 1.f);
    // Recul pendant une grande chute (on voit ou on va tomber)
    float fall = -world.player.vel.y * (world.gravity >= 0 ? 1.f : -1.f);
    float wantZoom = std::clamp((fall - 8.f) / 15.f, 0.f, 1.f) * kFallZoomMax;
    fallZoom += (wantZoom - fallZoom) * (1.f - std::exp(-1.5f * dt));
    float dist = kCamDistance * std::max(scale, 0.4f) + fallZoom * scale;

    float wantedY = p.y + camUp * kCamTargetHeight * scale;
    camTargetY += (wantedY - camTargetY) * (1.f - std::exp(-kCamHeightSmoothing * dt));
    if (std::fabs(wantedY - camTargetY) > 4.f) camTargetY = wantedY;   // teleportation : pas de long travelling
    Vector3 target = { p.x, camTargetY, p.z };

    // Distance libre derriere le lutin : rapprochement rapide, eloignement doux
    float dirX = -std::sin(camYaw) * std::cos(camPitch), dirY = camUp * std::sin(camPitch),
          dirZ = -std::cos(camYaw) * std::cos(camPitch);
    Vector3 full = { target.x + dirX * dist, target.y + dirY * dist, target.z + dirZ * dist };
    Vector3 free = unoccluded(world, target, full);
    float freeDist = std::sqrt((free.x - target.x) * (free.x - target.x) + (free.y - target.y) * (free.y - target.y)
                               + (free.z - target.z) * (free.z - target.z));
    if (camDist <= 0.f) camDist = freeDist;
    float rate = freeDist < camDist ? kCamPullIn : kCamEaseOut;
    camDist += (freeDist - camDist) * (1.f - std::exp(-rate * dt));
    camDist = std::min(camDist, freeDist + 0.05f);   // jamais derriere le mur
    Vector3 wanted = { target.x + dirX * camDist, target.y + dirY * camDist, target.z + dirZ * camDist };
    float k = 1.f - std::exp(-kCamSmoothing * dt);
    camera.position.x += (wanted.x - camera.position.x) * k;
    camera.position.y += (wanted.y - camera.position.y) * k;
    camera.position.z += (wanted.z - camera.position.z) * k;
    camera.target = target;
    // Roulis : le haut de la camera tourne autour de l'axe de visee (jamais nul)
    float sr = std::sin(camRoll);
    camera.up = { -std::cos(camYaw) * sr, camUp, std::sin(camYaw) * sr };

    // Secousse : bruit lisse (sommes de sinus), amplitude en shake^2
    shake = std::max(0.f, shake - kShakeDecay * dt);
    if (shake > 0.f) {
        float t = (float)GetTime() * 25.f, a = shake * shake * kShakeAmplitude * settings().shakeIntensity;
        Vector3 off = { a * (std::sin(t) + 0.5f * std::sin(t * 2.3f + 1.f)) / 1.5f,
                        a * (std::sin(t * 1.3f + 2.f) + 0.5f * std::sin(t * 3.1f)) / 1.5f,
                        a * (std::sin(t * 0.9f + 4.f) + 0.5f * std::sin(t * 2.7f + 3.f)) / 1.5f };
        camera.position = { camera.position.x + off.x, camera.position.y + off.y, camera.position.z + off.z };
        camera.target = { camera.target.x + off.x * 0.5f, camera.target.y + off.y * 0.5f, camera.target.z + off.z * 0.5f };
    }
}

void Game::spawnFx()
{
    // Le lutin se materialise : eclat de pixels lumineux
    Burst fx;
    fx.count = 40; fx.color = { 120, 255, 200, 255 }; fx.color2 = WHITE;
    fx.speed = 3.f; fx.size = 0.1f; fx.life = 0.55f; fx.gravity = -2.f; fx.drag = 3.f; fx.glow = true;
    fx.jitter = 0.6f;
    particles().burst(toV(world.player.pos), fx);
}

void Game::rollbackTrailFx()
{
    // Fantomes bleus le long du chemin parcouru pendant les dernieres secondes
    Burst ghost;
    ghost.count = 2; ghost.color = { 40, 110, 255, 150 }; ghost.color2 = { 120, 200, 255, 150 };
    ghost.speed = 0.6f; ghost.size = 0.18f; ghost.gravity = -1.f; ghost.drag = 2.f; ghost.glow = true;
    ghost.jitter = 0.25f;
    int i = 0;
    for (const auto& s : trail) {
        if (i++ % 4) continue;
        ghost.life = 0.35f + 0.5f * (playTime - s.first) / kTrailSeconds;   // le chemin s'efface du plus recent au plus ancien
        particles().burst(s.second, ghost);
    }
    trail.clear();
}

void Game::addShake(float amount) { shake = std::min(1.f, shake + amount); }   // intensite : voir updateCamera

void Game::glitchFx(Vector3 at, Color a, Color b)
{
    Burst fx;
    fx.count = 34; fx.color = a; fx.color2 = b;
    fx.speed = 4.5f; fx.size = 0.13f; fx.life = 0.5f; fx.gravity = 0.f; fx.drag = 3.f;
    fx.glow = true; fx.jitter = 0.5f;
    particles().burst(at, fx);
}

void Game::deathFx(Vector3 at)
{
    Burst fx;
    fx.count = 50; fx.color = { 255, 50, 40, 255 }; fx.color2 = { 255, 180, 40, 255 };
    fx.speed = 7.f; fx.size = 0.14f; fx.life = 0.9f; fx.gravity = 12.f; fx.jitter = 0.3f;
    particles().burst(at, fx);
    addShake(0.7f);
    flash = 0.45f;
    flashColor = { 255, 30, 30, 255 };
}

void Game::playerFx(const PlayerEvents& ev)
{
    const Entity& p = world.player;
    float up = world.gravity >= 0 ? 1.f : -1.f;
    float scale = p.size.y / 1.2f;
    Vector3 feet = { p.pos.x, p.pos.y - up * p.size.y / 2, p.pos.z };
    Burst dust;
    dust.color = { 210, 205, 220, 200 }; dust.color2 = { 160, 150, 170, 160 };
    dust.dir = { 0.f, up, 0.f }; dust.gravity = -1.5f; dust.drag = 4.f; dust.jitter = 0.2f * scale;
    dust.size = 0.12f * scale;
    if (ev.jumped) {
        dust.count = 8; dust.speed = 2.5f * scale; dust.spread = 0.8f; dust.life = 0.4f;
        particles().burst(feet, dust);
    }
    if (ev.landed) {
        float k = std::min(1.f, ev.impact / 20.f);
        dust.count = 6 + (int)(18 * k); dust.speed = (2.f + 5.f * k) * scale; dust.spread = 1.f; dust.life = 0.5f;
        particles().burst(feet, dust);
        if (ev.impact > 9.f) addShake(std::min(0.5f, (ev.impact - 9.f) / 30.f));
    }
    if (ev.footstep) {
        dust.count = 2; dust.speed = 1.2f * scale; dust.spread = 1.f; dust.life = 0.35f;
        particles().burst(feet, dust);
    }
    if (ev.picked) {
        Burst fx;
        fx.count = 26; fx.color = GOLD; fx.color2 = { 255, 255, 200, 255 };
        fx.speed = 3.5f; fx.size = 0.09f; fx.life = 0.7f; fx.gravity = -2.f; fx.drag = 2.f; fx.glow = true;
        particles().burst(toV(ev.giftPos), fx);
        addShake(0.1f);
    }
    if (ev.delivered) {
        Vector3 c = toV(ev.chimneyPos);
        Burst confetti;
        confetti.count = 70; confetti.rainbow = true; confetti.dir = { 0.f, up, 0.f }; confetti.spread = 0.55f;
        confetti.speed = 8.f; confetti.size = 0.11f; confetti.life = 1.8f; confetti.gravity = 9.f; confetti.drag = 1.2f;
        confetti.jitter = 0.4f;
        particles().burst(c, confetti);
        Burst sparks;
        sparks.count = 30; sparks.color = GOLD; sparks.color2 = WHITE; sparks.speed = 5.f; sparks.size = 0.08f;
        sparks.life = 0.6f; sparks.gravity = 0.f; sparks.drag = 3.f; sparks.glow = true;
        particles().burst(c, sparks);
        addShake(0.3f);
        flash = 0.25f;
        flashColor = GOLD;
        hitStop = kHitStop;
        stuckTime = 0.f;   // l'indice disparait, le compteur repart
        int left = chimneyCount(world) - chimneysDelivered(world);
        popupText = left > 0 ? TextFormat("Livre !  encore %d", left) : "Toutes les cheminees !";
        popupTime = kPopupDuration;
    }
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
    if (completeDelay > 0.f) {
        // Crash anime de fin de niveau : ralenti, puis ecran bleu
        completeDelay -= dt;
        particles().update(dt * 0.35f, world.gravity >= 0 ? 1.f : -1.f, false);
        updateCamera(dt * 0.35f, world.player.pos);
        float crash = 1.f - std::max(0.f, completeDelay) / kCompleteDelay;   // le crash s'aggrave
        fxGlitch = std::max(fxGlitch, 0.3f + 0.7f * crash);
        if (completeDelay <= 0.f) {
            openMenu(GameState::LevelComplete);
            playLevelUp();
        }
        return;
    }
    if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_P)) {
        restartHold = 0.f;   // sinon la barre "Maintiens R" reste figee sous le menu pause
        openMenu(GameState::Paused);
        return;
    }
    // R maintenu pour recommencer : un appui rate (R est a cote de E) n'efface plus les livraisons
    if (!IsKeyDown(KEY_R)) restartHold = 0.f;
    else if (restartHold >= 0.f) restartHold += dt;
    if (restartHold >= kRestartHold) {
        play(level);
        restartHold = -1.f;   // toujours enfonce : pas de second redemarrage avant de relacher
        return;
    }

    // Bugs debloques : actives / coupes a volonte
    for (int k = 0; k < 9; ++k)
        if (IsKeyPressed(KEY_ONE + k)) toggleGlitch(k);

    // Touches de debug moteur
    if (IsKeyPressed(KEY_F5)) {   // termine le niveau (ni etoile ni record)
        for (Entity& e : world.entities) if (e.kind == Kind::Chimney) e.used = true;
        skipped = true;
        if (levelInfo(level).finale) {   // finale : le serveur plante tout de suite, sans phase 2
            crashPhase = true;
            completeLevel();
            return;
        }
    }
    if (IsKeyPressed(KEY_F6)) debugAllBugs = !debugAllBugs;
    // Commandes lues une fois par image ; les appuis attendent le prochain pas de physique
    PlayerInput in = readPlayerInput(camYaw, camUp < 0);
    if (captureMode) { in.fwd = captureFwd; in.side = captureSide; }
    in.jumpPressed = in.jumpPressed || pendingInput.jumpPressed;
    in.interact = in.interact || pendingInput.interact;
    pendingInput = in;
    if (bannerTime > 0.f) bannerTime -= dt;

    // Micro-pause apres une livraison : le monde s'arrete un instant (les touches restent lues)
    if (hitStop > 0.f) {
        hitStop -= dt;
    } else {
        accumulator += dt;
        while (accumulator >= kFixedStep) {
            savePrevPositions();
            stepPlaying(kFixedStep);
            pendingInput.jumpPressed = pendingInput.interact = false;   // un appui = un seul pas
            accumulator -= kFixedStep;
            if (state != GameState::Playing || completeDelay > 0.f || hitStop > 0.f) { accumulator = 0.f; break; }
        }
    }
    renderAlpha = accumulator / kFixedStep;
    if (state != GameState::Playing) return;

    updateCamera(dt, interpolated(prevPlayerPos, world.player.pos));
    particles().update(dt, world.gravity >= 0 ? 1.f : -1.f, world.frozen);
    popupTime = std::max(0.f, popupTime - dt);
    rewindTime = std::max(0.f, rewindTime - dt);
    newBugTime = std::max(0.f, newBugTime - dt);
    for (float& v : panelPulse) v = std::max(0.f, v - dt * 2.5f);
    // Moins de 10 s : l'ecran gresille de plus en plus
    if (world.timeLeft < kTensionTime && GetRandomValue(0, 1000) < (int)(30 * (kTensionTime - world.timeLeft)))
        fxGlitch = std::max(fxGlitch, 0.25f);
}

void Game::savePrevPositions()
{
    prevPlayerPos = world.player.pos;
    prevMovers.clear();
    for (const Entity& e : world.entities)
        if (e.period > 0.f) prevMovers.push_back(e.pos);
}

Vec3 Game::interpolated(Vec3 a, Vec3 b) const
{
    float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
    if (dx * dx + dy * dy + dz * dz > kSnapDistance * kSnapDistance) return b;   // teleportation
    float t = renderAlpha;
    return { a.x + dx * t, a.y + dy * t, a.z + dz * t };
}

void Game::stepPlaying(float dt)
{
    world.timeLeft -= dt;
    playTime += dt;
    stuckTime += dt;
    Vector3 before = toV(world.player.pos);
    for (int i = 0; i < bugsAvailable(); ++i) glitches[i]->tick(world, dt);
    for (Glitch* g : active) g->update(world, dt);
    bool crushed = updateMovers(world, dt);
    PlayerEvents ev = updatePlayer(world, dt, pendingInput);
    playerFx(ev);
    updateHeat(dt);
    if (completeDelay > 0.f) return;   // finale : le serveur vient de planter
    // Teleportation par le monde qui boucle : eclat au bord de sortie et au bord d'arrivee
    Vector3 after = toV(world.player.pos);
    float jx = after.x - before.x, jy = after.y - before.y, jz = after.z - before.z;
    if (jx * jx + jy * jy + jz * jz > 9.f) {
        glitchFx(before, { 255, 200, 0, 255 }, { 255, 80, 0, 255 });
        glitchFx(after, { 255, 200, 0, 255 }, { 255, 255, 255, 255 });
        feedback(0.05f, 0.3f, { 255, 160, 0, 255 }, 0.f);
    }
    trail.push_back({ playTime, after });
    while (!trail.empty() && playTime - trail.front().first > kTrailSeconds) trail.pop_front();

    // Gravite qui s'inverse : le champ de vision s'ouvre d'un coup puis revient
    float gravitySign = world.gravity >= 0 ? 1.f : -1.f;
    if (gravitySign != lastGravitySign) {
        fxFov = kFovKick;
        lastGravitySign = gravitySign;
    }

    if (isOutOfLevel(world)) {
        crash("SEGMENTATION FAULT", "Tombe hors du niveau : retour au depart");
    } else if (crushed || touchesHazard(world)) {
        deathFx(toV(world.player.pos));
        crash("KERNEL PANIC", "Ecrase par un piege ou une plateforme : retour au depart");
    }

    int total = chimneyCount(world), done = chimneysDelivered(world);
    world.stability = (level + (total ? (float)done / total : 1.f)) / levelCount();

    bool allDelivered = total > 0 && done == total;
    if (allDelivered && levelInfo(level).finale && !crashPhase) {
        // Finale : le niveau ne se termine pas, il faut maintenant faire planter le serveur (updateHeat)
        crashPhase = true;
        stuckTime = 0.f;
        showBanner("PHASE 2 : FAIS PLANTER LE SERVEUR", "Allume plusieurs bugs a la fois : la surchauffe fait gagner", false);
        bannerTime = kIntroBannerDuration;
        feedback(0.25f, 0.6f, { 60, 120, 255, 255 }, 0.35f);
        playSfx(SFX_GLITCH);
    }
    if (allDelivered && !crashPhase) {
        completeLevel();
    } else if (world.timeLeft <= 0.f) {
        // Les bugs restent actifs : "Continuer" reprend tel quel (Reessayer et Menu les coupent via startLevel)
        world.timeLeft = 0.f;
        playSfx(SFX_CRASH);
        openMenu(GameState::Defeat);
    } else if (!timeWarned && world.timeLeft <= kTimeWarning && levelInfo(level).time > kTimeWarning) {
        timeWarned = true;
        showBanner("30 SECONDES AVANT LE CRASH", "Livre vite les dernieres cheminees", false);
    }
}

void Game::openMenu(GameState s)
{
    if (s == GameState::Settings || s == GameState::Controls || s == GameState::LevelSelect
        || s == GameState::Credits) {
        bool fromSub = state == GameState::Settings || state == GameState::Controls || state == GameState::LevelSelect
                    || state == GameState::Credits;
        if (!fromSub) returnState = state;
    }
    state = s;
    EnableCursor();
    SetMouseCursor(MOUSE_CURSOR_DEFAULT);   // la main des liens des credits
    menu.clear();
    Settings& st = settings();
    switch (s) {
    case GameState::MainMenu: {
        int cont = std::min(lastUnlocked(), levelCount() - 1);
        menu.button(ID_CONTINUE, TextFormat("Continuer  (%s)", levelLabel(cont)), cont > 0);
        menu.button(ID_NEW_GAME, "Nouvelle partie");
        menu.button(ID_LEVEL_SELECT, "Choisir un niveau");
        menu.button(ID_SETTINGS, "Parametres");
        menu.button(ID_CONTROLS, "Comment jouer");
        menu.button(ID_CREDITS, "Credits");
        menu.button(ID_QUIT, "Quitter");
        break;
    }
    case GameState::LevelSelect:
        // Deux sections (en-tetes non selectionnables) ; cadenas, etoiles et record dessines par drawMenuScreen.
        // levelSelectRow() doit suivre cet ordre.
        // Niveaux + 2 en-tetes + Retour : doit tenir en 720 px, ligne d'aide comprise et au-dessus du
        // bandeau "MODE JURY" (h - 28), lignes resserrees si besoin
        menu.compact(std::min(Menu::kTightItemH, (GetScreenHeight() / 2 + 170) / (levelCount() + 3)));
        menu.header("TUTORIEL");
        for (int i = 0; i < levelCount(); ++i) {
            if (i == firstStoryLevel()) menu.header("MODE HISTOIRE");
            menu.button(ID_LEVEL_0 + i,
                        i <= lastUnlocked() ? TextFormat("%s - %s", levelLabel(i), levelInfo(i).name)
                                            : TextFormat("%s - ???", levelLabel(i)),
                        i <= lastUnlocked());
        }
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
        menu.slider("Secousses", &st.shakeIntensity, 0.f, 1.f, 0.1f);
        menu.toggle("Flashs et clignotements", &st.screenFlashes);
        menu.button(ID_BACK, "Retour");
        break;
    case GameState::Controls:
        menu.button(ID_BACK, "Retour");
        break;
    case GameState::Credits:
        creditsOpenTime = GetTime();
        menu.button(ID_BACK, "Retour");
        break;
    case GameState::Paused:
        menu.button(ID_RESUME, "Reprendre");
        menu.button(ID_HINT, "Voir / cacher l'indice");
        menu.button(ID_RESTART, "Recommencer  (R maintenu)");
        menu.button(ID_SETTINGS, "Parametres");
        menu.button(ID_CONTROLS, "Comment jouer");
        menu.button(ID_MAIN_MENU, "Menu principal");
        menu.button(ID_QUIT, "Quitter le jeu");
        break;
    case GameState::LevelComplete:
        completeTime = GetTime();   // les etoiles apparaissent une a une
        starsShown = 0;
        // Apres l'histoire 4 : la finale ; apres la finale : boss (Tache 3) puis victoire
        menu.button(ID_NEXT_LEVEL, level + 1 >= levelCount() ? "Continuer"
                                   : levelInfo(level + 1).finale ? "Affronter l'ecran bleu" : "Niveau suivant");
        menu.button(ID_REPLAY, "Rejouer  (battre le record)");
        menu.button(ID_MAIN_MENU, "Menu principal");
        break;
    case GameState::Defeat:
        menu.button(ID_EXTEND, TextFormat("Continuer  (+%.0f s)", kExtendTime));
        menu.button(ID_RESTART, "Reessayer le niveau");
        menu.button(ID_MAIN_MENU, "Menu principal");
        break;
    case GameState::Victory:
        victoryFx = 0.f;
        menu.button(ID_LEVEL_SELECT, "Choisir un niveau");
        menu.button(ID_MAIN_MENU, "Menu principal");
        menu.button(ID_CREDITS, "Credits");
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
        case GameState::Controls:
        case GameState::Credits: id = ID_BACK; break;
        default: return;
        }
    }
    if (id >= ID_LEVEL_0) { play(id - ID_LEVEL_0); return; }
    switch (id) {
    case ID_CONTINUE: play(std::min(lastUnlocked(), levelCount() - 1)); break;
    case ID_NEW_GAME: play(0); break;
    case ID_LEVEL_SELECT: openMenu(GameState::LevelSelect); break;
    case ID_SETTINGS: openMenu(GameState::Settings); break;
    case ID_CONTROLS: openMenu(GameState::Controls); break;
    case ID_CREDITS: openMenu(GameState::Credits); break;
    case ID_QUIT: quitRequested = true; break;
    case ID_RESUME: resume(); break;
    case ID_RESTART: play(level); break;
    case ID_MAIN_MENU:
        startLevel(0);
        openMenu(GameState::MainMenu);
        break;
    case ID_NEXT_LEVEL: nextLevel(); break;
    case ID_REPLAY: play(level); break;
    case ID_EXTEND:   // chrono ecoule : on reprend avec les livraisons deja faites (l'etoile du temps est perdue)
        world.timeLeft = kExtendTime;
        resume();
        break;
    case ID_HINT: hintShown = !hintShown; break;
    case ID_BACK:
        if (state == GameState::Settings) saveSettings();
        openMenu(returnState);
        break;
    }
}

int Game::lastUnlocked() const
{
    return juryMode ? levelCount() - 1 : settings().maxLevelReached;
}

void Game::nextLevel()
{
    if (nextLevelPending) return;
    if (!settings().screenFlashes) { goToNextLevel(); return; }   // flashs coupes (photosensibilite) : transition directe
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
    // Mode jury (soutenance) : tous les niveaux ouverts pour la session, la sauvegarde n'est pas touchee
    if (IsKeyPressed(KEY_F9)) {
        juryMode = !juryMode;
        TraceLog(LOG_INFO, "GAME mode jury %s", juryMode ? "active" : "coupe");
        if (state == GameState::MainMenu || state == GameState::LevelSelect) {
            openMenu(state);   // reconstruit la liste (niveaux deverrouilles)
        }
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
        updatePlayer(world, dt, readPlayerInput(camYaw, camUp < 0));
        updateCamera(dt, world.player.pos);
        bossUpdate(world, dt);
        if (bossDone()) {
            playSfx(SFX_WIN);
            openMenu(GameState::Victory);
        }
        return;

    default: {
        // Tous les menus
        // Camera qui tourne : menu principal et ses sous-menus seulement (returnState peut etre ancien)
        bool sub = state == GameState::Settings || state == GameState::Controls || state == GameState::LevelSelect
                || state == GameState::Credits;
        bool background = state == GameState::MainMenu || (sub && returnState == GameState::MainMenu);
        if (state != GameState::Paused && background) orbitCamera(dt);
        if (state != GameState::Paused) particles().update(dt, 1.f, false);   // neige, confettis de fin de niveau
        if (state == GameState::LevelComplete) {   // un son par etoile qui apparait
            int due = std::clamp((int)std::floor((GetTime() - completeTime - kStarDelay) / kStarStagger) + 1, 0, runStars);
            if (due > starsShown) { starsShown = due; playMenuHover(); }
        }
        if (state == GameState::Victory && (victoryFx -= dt) <= 0.f) {   // confettis en continu
            victoryFx = 0.8f;
            Burst confetti;
            confetti.count = 90; confetti.rainbow = true; confetti.speed = 8.f; confetti.size = 0.12f;
            confetti.life = 2.5f; confetti.gravity = 6.f; confetti.drag = 1.f; confetti.jitter = 1.5f;
            Vector3 at = { camera.target.x + GetRandomValue(-30, 30) / 10.f, camera.target.y + 1.5f,
                           camera.target.z + GetRandomValue(-30, 30) / 10.f };
            particles().burst(at, confetti);
        }
        if (state == GameState::Credits) {
            // Un nom cliquable ouvre le GitHub de l'auteur
            int a = creditUnderMouse(GetScreenHeight() / 2 - 170);
            SetMouseCursor(a >= 0 ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT);
            if (a >= 0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) OpenURL(kAuthors[a].url);
        }
        int id = menu.update();
        if (menu.hovered()) playMenuHover();
        if (menu.changed()) applySettings();
        if (id != Menu::kNone) {
            playMenuClick();   // bouton active (ou retour) ; pas les curseurs, qui sonneraient a chaque cran
            handleMenu(id);
        }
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
        "1 - 8 : activer / couper un bug","R (maintenu) : recommencer",
        "Echap / P : pause",              "F11 : plein ecran",
    };
    int x0 = GetScreenWidth() / 2 - 300;
    for (int i = 0; i < 8; ++i)
        DrawText(lines[i], x0 + (i % 2) * 330, y + 176 + (i / 2) * 30, 20, SKYBLUE);
}

int Game::creditUnderMouse(int y) const
{
    Vector2 m = GetMousePosition();
    for (int i = 0; i < kAuthorCount; ++i)
        if (CheckCollisionPointRec(m, creditRect(i, y))) return i;
    return -1;
}

void Game::drawCredits(int y)
{
    const float t = (float)(GetTime() - creditsOpenTime);
    const int hover = creditUnderMouse(y);
    const bool flashes = settings().screenFlashes;
    for (int i = 0; i < kAuthorCount; ++i) {
        // Apparition en cascade : glisse depuis la gauche en fondu
        float k = std::clamp((t - i * kCreditStagger) / 0.3f, 0.f, 1.f);
        float ease = 1.f - (1.f - k) * (1.f - k);
        Rectangle r = creditRect(i, y);
        r.x -= (1.f - ease) * 40.f;
        bool on = i == hover;
        unsigned char a = (unsigned char)(255 * ease);
        DrawRectangleRec(r, { 20, 40, 90, (unsigned char)((on ? 200 : 130) * ease) });
        DrawRectangleLinesEx(r, on ? 2.f : 1.f, on ? Color{ 255, 210, 80, a } : Color{ 80, 140, 255, (unsigned char)(a * 0.8f) });
        const char* name = kAuthors[i].name;
        const char* link = kAuthors[i].url + 8;   // sans "https://"
        int nx = (int)(r.x + (r.width - MeasureText(name, 32)) / 2), ny = (int)r.y + 6;
        // De temps en temps, un nom "bugge" une fraction de seconde (decalages rouge / cyan)
        bool glitch = flashes && std::fmod(t + i * 1.7f, 3.1f) < 0.09f;
        if (glitch) {
            DrawText(name, nx - 3, ny, 32, { 255, 40, 120, (unsigned char)(a * 0.7f) });
            DrawText(name, nx + 3, ny, 32, { 40, 255, 255, (unsigned char)(a * 0.7f) });
        }
        DrawText(name, nx, ny, 32, { 255, 255, 255, a });
        int lw = MeasureText(link, 18);
        int lx = (int)(r.x + (r.width - lw) / 2), ly = (int)r.y + 42;
        Color lc = on ? Color{ 255, 210, 80, a } : Color{ 120, 190, 255, a };
        DrawText(link, lx, ly, 18, lc);
        if (on) DrawRectangle(lx, ly + 19, lw, 1, lc);   // souligne : c'est un lien
    }
    int yc = y + kAuthorCount * kCreditGap + 4;
    float k = std::clamp((t - kAuthorCount * kCreditStagger) / 0.4f, 0.f, 1.f);
    unsigned char a = (unsigned char)(255 * k);
    drawCentered("Et Claude (IA d'Anthropic), qui jure que chaque bug est une fonctionnalite.", yc, 20,
                 { 190, 190, 210, a });
    drawCentered("Fait avec raylib 5.5 en C++17  -  Game Jam de Noel Epitech 2026", yc + 40, 18, { 130, 130, 150, a });
    drawCentered("Clique sur un nom pour ouvrir son GitHub", yc + 64, 16, { 130, 130, 150, a });
}

void Game::drawLevelCompleteText(int y)
{
    // Ecran bleu facon Windows 10 : visage triste, collecte qui monte, bilan et etoiles a gauche,
    // bug debloque (ou niveau suivant) a droite. Le menu est dessine dessous par drawMenuScreen.
    const int w = GetScreenWidth();
    const int x0 = (int)(w * 0.12f), x1 = (int)(w * 0.55f), colW = w - x1 - 40;
    const float t = (float)(GetTime() - completeTime);
    const Color pale = { 190, 200, 240, 255 }, dim = { 150, 160, 215, 255 };
    DrawText(":(", x0, y, 110, RAYWHITE);
    DrawText("Le serveur du Pere Noel a rencontre un probleme.", x0, y + 116, 26, RAYWHITE);
    int pct = (int)(100.f * std::clamp(t / 0.9f, 0.f, 1.f));
    DrawText(TextFormat("Collecte des cadeaux : %d %%", pct), x0, y + 150, 20, pale);
    const bool finale = levelInfo(level).finale;
    DrawText(finale ? "FINALE TERMINEE" : TextFormat("%s TERMINE", levelLabel(level, true)), x0, y + 186, 44, RAYWHITE);

    // Trois etoiles qui apparaissent une a une en grossissant ; celles qui manquent restent en contour
    const int sy = y + 268;
    for (int i = 0; i < 3; ++i) {
        Vector2 c = { (float)(x0 + 26 + i * 64), (float)sy };
        float k = (t - kStarDelay - i * kStarStagger) / kStarPop;   // 0 -> 1 : apparition
        if (i < runStars && k > 0.f) drawStar(c, 26.f * (1.f + 0.4f * (1.f - std::min(k, 1.f))), kStarGold);
        else drawStar(c, 26.f, kStarOff, false);
    }
    // Detail : une ligne par etoile
    int ly = sy + 42;
    auto line = [&](bool ok, const char* text) {
        drawStar({ (float)x0 + 9.f, (float)ly + 9.f }, 9.f, ok ? kStarGold : kStarOff, ok);
        DrawText(text, x0 + 28, ly, 20, ok ? RAYWHITE : dim);
        ly += 27;
    };
    const float par = levelPar(level);
    if (skipped) {
        DrawText("Niveau passe (F5) : ni etoile ni record", x0, ly, 20, dim);
        ly += 27;
    } else {
        line(true, "Niveau termine");
        line(playTime <= par, TextFormat("Temps %s  (objectif %s)", formatTime(playTime).c_str(), formatTime(par, false).c_str()));
        line(crashes == 0, crashes == 0 ? "Aucun plantage" : TextFormat("Plantages : %d", crashes));
    }
    DrawText(TextFormat("Bugs declenches : %d", bugUses), x0, ly + 4, 20, pale);
    ly += 31;
    if (!skipped && newRecord)
        DrawText(prevBest > 0.f ? TextFormat("NOUVEAU RECORD !  (ancien : %s)", formatTime(prevBest).c_str()) : "NOUVEAU RECORD !",
                 x0, ly, 20, kStarGold);
    else if (!skipped)
        DrawText(TextFormat("Record : %s", formatTime(prevBest).c_str()), x0, ly, 20, pale);
    DrawText("Code d'arret : SANTA_SERVER_EXCEPTION (0x0000002A)", x0, ly + 30, 16, dim);

    // Colonne de droite : ce qui attend le joueur
    int ry = y + 244;
    if (finale) {
        DrawText("SERVEUR HORS SERVICE", x1, ry, 24, GOLD);
        ry += 38;
        ry += 8 + drawWrapped("Tu as provoque le pire bug possible : le serveur a plante pour de bon.", x1, ry, colW, 26, RAYWHITE);
        drawWrapped("Il redemarre enfin, sans ses bugs. La tournee du Pere Noel peut partir.", x1, ry, colW, 22, SKYBLUE);
        return;
    }
    if (level + 1 >= levelCount() || levelInfo(level + 1).finale) {
        DrawText("DERNIER TEST REUSSI", x1, ry, 24, GOLD);
        ry += 38;
        ry += drawWrapped("Le serveur central ne repond plus...", x1, ry, colW, 26, RAYWHITE);
        ry += 8 + drawWrapped("Un ecran bleu geant bloque la tournee.", x1, ry + 8, colW, 22, SKYBLUE);
        ry += 8 + drawWrapped("Le Pere Noel compte sur toi.", x1, ry, colW, 22, SKYBLUE);
        if (level + 1 < levelCount())
            drawWrapped("FINALE : livre ses cheminees, puis fais-le planter pour de bon.", x1, ry + 8, colW, 20, GOLD);
        return;
    }
    if (levelInfo(level + 1).bugs <= levelInfo(level).bugs) {
        // Pas de nouveau bug : entree dans le mode histoire, ou test suivant
        bool entering = level + 1 == firstStoryLevel();
        DrawText(entering ? "MODE HISTOIRE DEBLOQUE" : "TEST SUIVANT", x1, ry, 24, GOLD);
        ry += 38;
        ry += 8 + drawWrapped(TextFormat("%s : %s", levelLabel(level + 1), levelInfo(level + 1).name), x1, ry, colW, 30, RAYWHITE);
        drawWrapped(entering ? "Fini le tutoriel : tous les bugs a la fois, chaque cheminee en demande plusieurs."
                             : levelInfo(level + 1).intro,
                    x1, ry, colW, 20, SKYBLUE);
        return;
    }
    int unlocked = levelInfo(level + 1).bugs - 1;   // bug debloque pour le niveau suivant
    if (unlocked >= 0 && unlocked < (int)glitches.size()) {
        const Glitch* g = glitches[unlocked].get();
        DrawText("NOUVEAU BUG DEBLOQUE", x1, ry, 24, GOLD);
        ry += 38;
        ry += 8 + drawWrapped(TextFormat("[%d] %s", unlocked + 1, g->name()), x1, ry, colW, 30, RAYWHITE);
        ry += 8 + drawWrapped(g->description(), x1, ry, colW, 20, SKYBLUE);
        drawWrapped(TextFormat("Touche %d : l'activer ou le couper, quand tu veux.", unlocked + 1), x1, ry, colW, 18, LIGHTGRAY);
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
    case GameState::LevelSelect: {
        drawOverlay({ 10, 20, 40, 200 });
        drawCentered("CHOISIR UN NIVEAU", h / 2 - 300, 48, RAYWHITE);
        menu.draw(h / 2 - 235);
        // A cote de chaque niveau : cadenas s'il est verrouille, sinon record d'etoiles et meilleur temps
        float a = menu.openFade();
        for (int i = 0; i < levelCount(); ++i) {
            Rectangle r = menu.itemRect(levelSelectRow(i));
            if (r.width <= 0.f) continue;
            float cy = r.y + r.height / 2.f;
            if (i > lastUnlocked()) {
                drawLock((int)r.x + 14, (int)cy - 10, ColorAlpha({ 110, 110, 120, 255 }, a));
                continue;
            }
            int got = bestStars(i);
            for (int s = 0; s < 3; ++s)
                drawStar({ r.x + r.width + 32.f + s * 24.f, cy }, 9.f, ColorAlpha(s < got ? kStarGold : kStarOff, a), s < got);
            float best = bestTime(i);
            if (best > 0.f) DrawText(formatTime(best).c_str(), (int)(r.x + r.width + 104.f), (int)cy - 9, 18, ColorAlpha(RAYWHITE, a));
        }
        break;
    }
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
    case GameState::Credits:
        drawOverlay({ 10, 20, 40, 220 });
        drawCentered("CREDITS", h / 2 - 280, 48, RAYWHITE);
        drawCentered("Le serveur du Pere Noel a ete casse par :", h / 2 - 215, 22, GOLD);
        drawCredits(h / 2 - 170);
        menu.draw(h / 2 + 200);
        break;
    case GameState::Paused: {
        drawOverlay({ 0, 0, 0, 160 });
        drawCentered("PAUSE", h / 2 - 300, 56, RAYWHITE);
        drawCentered(TextFormat("%s : %s", levelLabel(level), levelInfo(level).name), h / 2 - 232, 22, GOLD);
        drawCentered(TextFormat("Cheminees %d / %d     Temps restant %s     Plantages %d", chimneysDelivered(world),
                                chimneyCount(world), formatTime(world.timeLeft, false).c_str(), crashes),
                     h / 2 - 202, 20, LIGHTGRAY);
        menu.draw(h / 2 - 166);
        if (hintShown) {
            // Indice a la demande : cheminee restante la plus proche (mode histoire), sinon la consigne du niveau
            const char* hint = currentHint(true);
            if (!hint) hint = levelInfo(level).intro;
            const int bw = 900, bx = (GetScreenWidth() - bw) / 2, by = h / 2 + 186;
            DrawRectangle(bx, by, bw, 96, { 0, 0, 30, 220 });
            DrawRectangleLines(bx, by, bw, 96, { 255, 200, 0, 200 });
            DrawText("INDICE", bx + 12, by + 10, 20, GOLD);
            drawWrapped(hint, bx + 12, by + 38, bw - 24, 20, RAYWHITE);
        }
        break;
    }
    case GameState::LevelComplete:
        drawOverlay({ 0, 0, 110, 235 });   // ecran bleu
        drawLevelCompleteText(28);
        menu.draw(h / 2 + 150);
        break;
    case GameState::Defeat: {
        drawOverlay({ 120, 20, 20, 220 });
        drawCentered("CRASH TOTAL", h / 2 - 230, 64, RAYWHITE);
        drawCentered("Le chrono est ecoule. Continue pour garder tes livraisons.", h / 2 - 150, 24, LIGHTGRAY);
        drawCentered(TextFormat("Cheminees livrees : %d / %d", chimneysDelivered(world), chimneyCount(world)), h / 2 - 112, 22, GOLD);
        const char* hint = currentHint(true);
        if (!hint) hint = levelInfo(level).intro;
        int size = MeasureText(hint, 20) < GetScreenWidth() - 40 ? 20 : 16;
        drawCentered("INDICE", h / 2 - 76, 16, GOLD);
        drawCentered(hint, h / 2 - 56, size, RAYWHITE);
        menu.draw(h / 2 - 10);
        break;
    }
    case GameState::Victory: {
        drawOverlay({ 20, 90, 40, 200 });
        drawCentered("NOEL EST SAUVE", h / 2 - 260, 64, RAYWHITE);
        drawCentered("Le serveur redemarre. Joyeux Noel !", h / 2 - 180, 24, LIGHTGRAY);
        // Bilan de la tournee : etoiles et temps des records (sauvegarde et session en cours), rang
        int stars = 0, finished = 0;
        float total = 0.f;
        for (int i = 0; i < levelCount(); ++i) {
            stars += bestStars(i);
            float b = bestTime(i);
            if (b > 0.f) { total += b; ++finished; }
        }
        const int maxStars = 3 * levelCount();
        float share = (float)stars / (float)maxStars;
        const char* starLine = TextFormat("Etoiles : %d / %d", stars, maxStars);
        int sw = MeasureText(starLine, 30), cx = GetScreenWidth() / 2;
        drawStar({ (float)(cx - sw / 2 - 30), (float)(h / 2 - 115) }, 16.f, kStarGold);
        drawStar({ (float)(cx + sw / 2 + 30), (float)(h / 2 - 115) }, 16.f, kStarGold);
        drawCentered(starLine, h / 2 - 130, 30, kStarGold);
        if (finished > 0)
            drawCentered(TextFormat("Temps total des records : %s   (%d / %d niveaux)", formatTime(total, false).c_str(),
                                    finished, levelCount()),
                         h / 2 - 88, 20, RAYWHITE);
        if (stars > 0)
            drawCentered(TextFormat("Rang : %s", share < 0.5f ? "Stagiaire" : share < 0.8f ? "Lutin confirme"
                                                 : share < 1.f ? "Chef d'atelier" : "Pere Noel du code"),
                         h / 2 - 54, 30, GOLD);
        else
            drawCentered("Finis des niveaux sans F5 pour gagner des etoiles et un rang.", h / 2 - 50, 20, GOLD);
        menu.draw(h / 2);
        break;
    }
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
        Rectangle row = { (float)x + 4, (float)y - 4, (float)kPanelWidth - 8, (float)rowH - 4 };
        if (on) DrawRectangleRec(row, { 120, 20, 20, 140 });
        // Eclair quand on vient d'activer / couper ce bug
        float pulse = i < 16 ? panelPulse[i] : 0.f;
        if (pulse > 0.f) {
            Color glow = g->instant() ? GOLD : on ? Color{ 255, 120, 90, 255 } : Color{ 160, 200, 255, 255 };
            DrawRectangleRec(row, ColorAlpha(glow, 0.45f * pulse));
            DrawRectangleLinesEx(row, 2, ColorAlpha(glow, pulse));
        }
        // Bug tout juste debloque : cadre dore qui clignote et etiquette NOUVEAU
        if (i == levelInfo(level).bugs - 1 && newBugTime > 0.f && !debugAllBugs) {
            float blink = 0.5f + 0.5f * std::sin((float)GetTime() * 8.f);
            DrawRectangleLinesEx(row, 2, ColorAlpha(GOLD, 0.4f + 0.6f * blink));
            DrawText("NOUVEAU", x + kPanelWidth - 12 - MeasureText("NOUVEAU", 14), y + 22, 14,
                     ColorAlpha(GOLD, 0.5f + 0.5f * blink));
        }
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
    DrawText(TextFormat(crashPhase ? "CRASH DU SERVEUR %3.0f%%" : "CHARGE SERVEUR %3.0f%%", heat * 100.f), x + 12, gy, 14,
             blink ? WHITE : gc);
    const float boost = crashPhase ? kCrashPhaseHeat : 1.f;   // finale, phase 2 : la surchauffe fait gagner
    const char* rate = crashPhase && completeDelay > 0.f ? "PLANTE !"
                     : n >= 2 ? TextFormat("+%.0f%%/s", (n - 1) * kHeatPerExtraBug * boost * 100.f)
                     : crashPhase ? "2 bugs ou plus" : "1 bug : gratuit";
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

void Game::drawOffscreenMarkers()
{
    int w = GetScreenWidth(), h = GetScreenHeight();
    const float margin = 56.f, panelBottom = 10.f + 46.f * (glitches.size() + 1) + 40.f;
    Vector2 center = { w * 0.5f, h * 0.5f };
    Vector3 fwd = { camera.target.x - camera.position.x, camera.target.y - camera.position.y,
                    camera.target.z - camera.position.z };
    std::vector<const Entity*> targets;
    if (world.carryingGift) targets = objectives(world);              // toutes les cheminees restantes
    else if (const Entity* g = nearestObjective(world)) targets.push_back(g);   // le cadeau le plus proche
    const Entity* nearest = nearestObjective(world);
    float t = (float)GetTime();

    for (const Entity* e : targets) {
        float dir;
        Vector3 a = objectiveAnchor(*e, dir);
        Vector3 rel = { a.x - camera.position.x, a.y - camera.position.y, a.z - camera.position.z };
        bool behind = rel.x * fwd.x + rel.y * fwd.y + rel.z * fwd.z < 0.f;
        Vector2 s = GetWorldToScreen(a, camera);
        bool onScreen = !behind && s.x > margin && s.x < w - margin && s.y > margin && s.y < h - 110.f;
        if (onScreen) continue;   // visible : la fleche 3D suffit
        Vector2 v = { s.x - center.x, s.y - center.y };
        if (behind) v = { -v.x, -v.y };
        if (v.x == 0.f && v.y == 0.f) v = { 0.f, 1.f };
        // Ramene sur le bord de l'ecran (en evitant le panneau des bugs et la barre du bas)
        float right = w - margin, top = margin, bottom = h - 120.f, left = margin;
        float k = 1e9f;
        if (v.x > 0) k = std::min(k, (right - center.x) / v.x);
        if (v.x < 0) k = std::min(k, (left - center.x) / v.x);
        if (v.y > 0) k = std::min(k, (bottom - center.y) / v.y);
        if (v.y < 0) k = std::min(k, (top - center.y) / v.y);
        Vector2 p = { center.x + v.x * k, center.y + v.y * k };
        if (p.y < panelBottom && p.x > w - kPanelWidth - 70) p.x = w - kPanelWidth - 70.f;

        float len = std::sqrt(v.x * v.x + v.y * v.y);
        Vector2 d = { v.x / len, v.y / len }, n = { -d.y, d.x };
        Color c = e->kind == Kind::Gift ? kGiftColor : kChimneyColor;
        float pulse = e == nearest ? 1.f + 0.12f * std::sin(t * 6.f) : 0.85f;
        float r = 22.f * pulse;
        // Pastille + pointe vers la cible
        Vector2 tip = { p.x + d.x * (r + 20.f), p.y + d.y * (r + 20.f) };
        Vector2 b1 = { p.x + d.x * (r - 4.f) + n.x * 15.f, p.y + d.y * (r - 4.f) + n.y * 15.f };
        Vector2 b2 = { p.x + d.x * (r - 4.f) - n.x * 15.f, p.y + d.y * (r - 4.f) - n.y * 15.f };
        DrawCircleV(p, r + 3.f, { 0, 0, 0, 150 });
        DrawTriangle(tip, b2, b1, c);
        DrawTriangle(tip, b1, b2, c);
        DrawCircleV(p, r, ColorAlpha(c, 0.9f));
        DrawCircleV(p, r - 4.f, { 20, 20, 40, 230 });
        // Icone : cadeau (boite + ruban) ou cheminee (conduit + fumee)
        if (e->kind == Kind::Gift) {
            DrawRectangle((int)p.x - 8, (int)p.y - 5, 16, 12, c);
            DrawRectangle((int)p.x - 1, (int)p.y - 5, 3, 12, RED);
            DrawRectangle((int)p.x - 9, (int)p.y - 9, 18, 4, c);
        } else {
            DrawRectangle((int)p.x - 6, (int)p.y - 4, 12, 12, c);
            DrawRectangle((int)p.x - 8, (int)p.y - 7, 16, 4, c);
            DrawCircle((int)p.x + 2, (int)p.y - 12, 3, { 200, 200, 210, 200 });
        }
        const char* txt = TextFormat("%d m", (int)std::round(dist3(e->pos, world.player.pos)));
        // Distance du cote oppose a la pointe (ne la cache pas)
        int tw = MeasureText(txt, 16);
        Vector2 tp = { p.x - d.x * (r + 16.f) - tw / 2.f, p.y - d.y * (r + 14.f) - 8.f };
        DrawText(txt, (int)tp.x + 1, (int)tp.y + 1, 16, BLACK);
        DrawText(txt, (int)tp.x, (int)tp.y, 16, RAYWHITE);
    }
}

void Game::drawPlayingHud(bool banner)
{
    drawHUD(world);
    drawRunHud();   // etoiles en direct, R maintenu (lot progression)
    if (state == GameState::Playing) drawOffscreenMarkers();
    int h = GetScreenHeight();
    const char* goal = crashPhase ? "Allume plusieurs bugs a la fois : fais planter le serveur !"
        : world.carryingGift ? "Livre le cadeau dans une cheminee (fleche rouge)"
        : "Ramasse un cadeau (fleche jaune)";
    DrawRectangle(0, h - 70, GetScreenWidth(), 70, { 0, 0, 0, 140 });
    drawCentered(goal, h - 60, 24, crashPhase ? SKYBLUE : world.carryingGift ? RED : GOLD);
    drawCentered(TextFormat("%s  -  Cheminees : %d / %d  -  Echap : pause", levelLabel(level), chimneysDelivered(world),
                            chimneyCount(world)), h - 30, 20, RAYWHITE);
    if (canPickup(world)) drawCentered("[E] Ramasser", h - 120, 30, RAYWHITE);
    if (canDeliver(world)) drawCentered("[E] Livrer", h - 120, 30, RAYWHITE);
    // Indice apres un long moment sans livraison (masque quand une action E est proposee)
    const char* hint = state == GameState::Playing ? currentHint() : nullptr;
    if (hint && !canPickup(world) && !canDeliver(world)) {
        unsigned char a = (unsigned char)(255 * std::min(1.f, (stuckTime - kHintDelay) / 1.5f));   // fondu
        int size = MeasureText(hint, 20) < GetScreenWidth() - 40 ? 20 : 16;
        DrawRectangle(0, h - 128, GetScreenWidth(), 54, { 0, 0, 0, (unsigned char)(a * 0.55f) });
        drawCentered("INDICE", h - 124, 16, { 255, 200, 0, a });
        drawCentered(hint, h - 104, size, { 255, 255, 255, a });
    }
    drawGlitchPanel();
    if (banner) drawBanner();
}

void Game::drawRunHud()
{
    // Sous le HUD de la Tache 3 : chrono ecoule / objectif et zero plantage, avec l'etoile encore possible ou perdue
    if (completeDelay > 0.f) return;
    const float par = levelPar(level);
    const bool timeOk = playTime <= par, crashOk = crashes == 0;
    const Color off = { 170, 175, 200, 255 };
    const int x = 10, y = 62;
    DrawRectangle(x - 4, y - 4, 232, 52, { 0, 0, 0, 110 });
    drawStar({ (float)x + 9.f, (float)y + 9.f }, 9.f, timeOk ? kStarGold : kStarOff, timeOk);
    DrawText(TextFormat("%s / %s", formatTime(playTime).c_str(), formatTime(par, false).c_str()), x + 26, y, 20,
             timeOk ? RAYWHITE : off);
    drawStar({ (float)x + 9.f, (float)y + 33.f }, 9.f, crashOk ? kStarGold : kStarOff, crashOk);
    DrawText(crashOk ? "Sans plantage" : TextFormat("Plantages : %d", crashes), x + 26, y + 24, 20, crashOk ? RAYWHITE : off);

    // R maintenu : barre qui se remplit avant de recommencer
    if (restartHold > 0.f) {
        const int cx = (GetScreenWidth() - kPanelWidth) / 2, by = GetScreenHeight() / 2 + 40, bw = 320;
        const char* txt = "Maintiens R : recommencer";
        DrawRectangle(cx - bw / 2 - 14, by - 36, bw + 28, 66, { 0, 0, 0, 170 });
        DrawText(txt, cx - MeasureText(txt, 20) / 2, by - 26, 20, RAYWHITE);
        DrawRectangle(cx - bw / 2, by + 6, bw, 10, { 60, 60, 80, 255 });
        DrawRectangle(cx - bw / 2, by + 6, (int)(bw * std::min(1.f, restartHold / kRestartHold)), 10, kChimneyColor);
    }
}

const char* Game::currentHint(bool force) const
{
    if (!force && stuckTime < kHintDelay) return nullptr;
    if (crashPhase) return kCrashPhaseHint;   // finale, phase 2 : plus de cheminee, il faut faire planter le serveur
    const char* best = nullptr;
    float bestD = 1e9f;
    const Vec3& p = world.player.pos;
    for (const Entity& e : world.entities) {
        if (e.kind != Kind::Chimney || e.used) continue;
        const char* text = chimneyHint(e);
        float dx = e.pos.x - p.x, dy = e.pos.y - p.y, dz = e.pos.z - p.z;
        float d = dx * dx + dy * dy + dz * dz;
        if (text && d < bestD) { bestD = d; best = text; }
    }
    return best;
}

void Game::drawScreenFx()
{
    int w = GetScreenWidth(), h = GetScreenHeight();
    bool playing = state == GameState::Playing;
    // THREAD_DEADLOCK : image teintee de bleu, bords assombris
    if (world.frozen && playing) {
        DrawRectangle(0, 0, w, h, { 60, 110, 200, 40 });
        Color edge = { 10, 20, 60, 170 }, none = { 10, 20, 60, 0 };
        int b = h / 5;
        DrawRectangleGradientV(0, 0, w, b, edge, none);
        DrawRectangleGradientV(0, h - b, w, b, none, edge);
        DrawRectangleGradientH(0, 0, b, h, edge, none);
        DrawRectangleGradientH(w - b, 0, b, h, none, edge);
    }
    float crash = playing && completeDelay > 0.f ? 1.f - completeDelay / kCompleteDelay : 0.f;   // 0 -> 1
    bool flashes = settings().screenFlashes;   // desactivables (photosensibilite)
    // Fin de niveau : l'ecran bleu monte par-dessus le crash
    if (crash > 0.5f) DrawRectangle(0, 0, w, h, ColorAlpha({ 0, 0, 120, 255 }, (crash - 0.5f) * 2.f));
    if (flash > 0.f && flashes) DrawRectangle(0, 0, w, h, ColorAlpha(flashColor, std::min(0.6f, flash)));
    // Chrono sous tension
    if (playing && completeDelay <= 0.f && world.timeLeft < kTensionTime) {
        float t = (float)GetTime();
        float beat = std::fmod(world.timeLeft, 1.f);   // 1 -> 0 a chaque seconde
        int size = (int)(64 + 30 * beat * beat);
        const char* txt = TextFormat("%d", (int)std::ceil(world.timeLeft));
        int x = (w - kPanelWidth - MeasureText(txt, size)) / 2 + (int)(std::sin(t * 50.f) * 2.f);
        DrawText(txt, x + 4, 24 + 4, size, { 0, 0, 0, 140 });
        DrawText(txt, x, 24, size, { 255, (unsigned char)(60 + 120 * (1.f - beat)), 50, 255 });
    }
    // Retour en arriere : cassette rembobinee (teinte bleue, lignes de defilement, << REWIND)
    if (rewindTime > 0.f && playing) {
        float k = rewindTime / kRewindFx;   // 1 -> 0
        float t = (float)GetTime();
        DrawRectangle(0, 0, w, h, { 40, 90, 220, (unsigned char)(70 * k) });
        if (flashes) {
            for (int j = 0; j < 3; ++j) {   // bandes de bruit qui remontent l'ecran
                int y = h - (int)std::fmod(t * 1400.f + j * h / 3.f, (float)h);
                DrawRectangle(0, y, w, 4 + j * 3, { 255, 255, 255, (unsigned char)(70 * k) });
                for (int q = 0; q < 12; ++q)
                    DrawRectangle(GetRandomValue(0, w), y + GetRandomValue(-10, 10), GetRandomValue(10, 80), 2,
                                  { 200, 230, 255, (unsigned char)(120 * k) });
            }
        }
        if (std::fmod(t, 0.2f) < 0.14f || !flashes) {
            unsigned char a = (unsigned char)(255 * std::min(1.f, k * 2.f));
            int sz = 44, y = (int)(h * 0.16f);
            int x = (w - kPanelWidth - (64 + MeasureText("REWIND", sz))) / 2;   // centre de la zone de jeu
            // Deux triangles "<<" puis le texte
            for (int q = 0; q < 2; ++q) {
                float ox = (float)(x + q * 26);
                DrawTriangle({ ox, y + sz / 2.f }, { ox + 26.f, y + (float)sz }, { ox + 26.f, (float)y }, { 255, 255, 255, a });
            }
            DrawText("REWIND", x + 64 + 3, y + 3, sz, { 20, 40, 120, a });
            DrawText("REWIND", x + 64, y, sz, { 255, 255, 255, a });
        }
    }
    // "+1" de livraison : monte et s'efface
    if (popupTime > 0.f && state == GameState::Playing) {
        float t = 1.f - popupTime / kPopupDuration;   // 0 -> 1
        float pop = t < 0.15f ? t / 0.15f : 1.f;       // grossit vite au debut
        int size = (int)(30 + 18 * pop - 6 * t);
        int y = (int)(h * 0.36f - 60 * t);
        const char* txt = popupText.c_str();
        unsigned char a = (unsigned char)(255 * std::min(1.f, popupTime * 2.f));
        int x = (w - kPanelWidth - MeasureText(txt, size)) / 2;
        DrawText(txt, x + 3, y + 3, size, { 0, 0, 0, (unsigned char)(a / 2) });
        DrawText(txt, x, y, size, { 255, 220, 90, a });
    }
}

void Game::drawScene(const Camera3D& cam)
{
    ClearBackground({ 20, 24, 40, 255 });
    BeginMode3D(cam);
    drawLevel(world, cam);
    if (state == GameState::Playing || state == GameState::Paused || state == GameState::Boss) drawPlayer(world, cam);
    if (state == GameState::Playing) { drawMarkers(world); drawGuide(world); }
    particles().draw();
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
    const bool transition = screenGlitchActive();   // gros glitch : toute la frame passe par l'effet
    if (transition) beginScreenGlitch();

    // Affichage entre deux pas de physique : positions interpolees, remises en place apres le dessin
    bool lerp = state == GameState::Playing || state == GameState::Paused;
    Vec3 realPlayer = world.player.pos;
    std::vector<Vec3> realMovers;
    if (lerp) {
        world.player.pos = interpolated(prevPlayerPos, realPlayer);
        size_t i = 0;
        for (Entity& e : world.entities) {
            if (e.period <= 0.f) continue;
            realMovers.push_back(e.pos);
            if (i < prevMovers.size()) e.pos = interpolated(prevMovers[i], e.pos);
            ++i;
        }
    }

    // Camera de rendu : champ de vision elargi (gravite qui s'inverse). La secousse est deja dans camera.
    Camera3D cam = camera;
    cam.fovy = camera.fovy + fxFov;

    // Parasites a l'ecran (desactivables : photosensibilite)
    float g = settings().screenFlashes && !transition ? glitchAmount() : 0.f;   // pas de rendu dans une texture imbrique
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
    if (lerp) {
        world.player.pos = realPlayer;
        size_t i = 0;
        for (Entity& e : world.entities)
            if (e.period > 0.f && i < realMovers.size()) e.pos = realMovers[i++];
    }
    drawScreenFx();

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
    if (juryMode) {
        const char* t = "MODE JURY   F5 : niveau termine   F9 : couper";
        DrawText(t, GetScreenWidth() - MeasureText(t, 18) - 12, GetScreenHeight() - 28, 18, { 255, 200, 0, 200 });
    }
    if (transition) endScreenGlitch();
    if (!shotPath.empty()) {   // mode capture : l'image qu'on vient de dessiner
        rlDrawRenderBatchActive();   // le HUD 2D est encore dans le lot de dessin
        Image img = LoadImageFromScreen();
        // Sans FLAG_WINDOW_HIGHDPI, l'image lue fait la taille ecran x echelle Windows : l'image utile est en bas a gauche
        int rw = GetRenderWidth(), rh = GetRenderHeight();
        if (img.width > rw || img.height > rh) ImageCrop(&img, { 0.f, (float)(img.height - rh), (float)rw, (float)rh });
        ExportImage(img, shotPath.c_str());
        UnloadImage(img);
        shotPath.clear();
    }
    EndDrawing();
}

void Game::captureStart(const CaptureSetup& c)
{
    captureMode = true;
    captureFwd = c.fwd;
    captureSide = c.side;
    if (c.level >= 0) {
        play(std::min(c.level, levelCount() - 1));
        for (int k : c.bugs) toggleGlitch((size_t)(k - 1));
        if (c.hasPos) { world.player.pos = c.pos; resetPlayerMotion(); savePrevPositions(); }
        if (c.yaw > -999.f) camYaw = c.yaw;
        if (c.pitch > -999.f) camPitch = c.pitch;
        if (!c.banner) bannerTime = 0.f;
        crashes = c.crashes;
        hintShown = c.hint;
        if (c.delivered)   // cheminees livrees : fin du niveau, ou phase 2 de la finale, au premier pas
            for (Entity& e : world.entities) if (e.kind == Kind::Chimney) e.used = true;
        updateCamera(1.f / 60.f, world.player.pos);   // camera valide des la premiere image (menu pause par-dessus)
    }
    if (c.menu) {
        std::string m = c.menu;
        GameState s = m == "levels" ? GameState::LevelSelect : m == "pause" ? GameState::Paused
                    : m == "complete" ? GameState::LevelComplete : m == "credits" ? GameState::Credits
                    : m == "controls" ? GameState::Controls : m == "settings" ? GameState::Settings
                    : m == "victory" ? GameState::Victory : m == "defeat" ? GameState::Defeat
                    : GameState::MainMenu;
        if (s == GameState::LevelComplete) finishRun();   // etoiles et record (settings.cfg n'est pas ecrit en capture)
        openMenu(s);
    }
    EnableCursor();
}
