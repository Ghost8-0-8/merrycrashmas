#include "level/bonus.hpp"
#include "core/settings.hpp"
#include "level/level.hpp"
#include "rlgl.h"
#include <cmath>
#include <cstdio>

namespace {
constexpr float kPickHalf = 0.35f;        // m, demi-cote de la zone de ramassage (contact avec la boite du lutin)
constexpr float kFileW = 0.34f, kFileH = 0.44f, kFileD = 0.05f;   // feuille dessinee (m)
constexpr float kBob = 0.08f;             // m, flottement (dessin seulement : la zone ne bouge pas)
constexpr float kSpin = 1.6f;             // rad/s
constexpr float kGlitchRate = 9.f;        // tirages du glitch par seconde
constexpr float kXrayAlpha = 0.22f;       // lueur vue a travers les murs (indice discret)
const Color kFileColor = { 120, 255, 170, 255 };   // vert terminal
const Color kGlitchA = { 255, 0, 200, 255 }, kGlitchB = { 0, 230, 255, 255 };

// Un fichier par niveau ; ok = false : pas de fichier (niveau 0, le village).
// Le bug a utiliser est dans le commentaire ; chaque cachette est prouvee par tests/level_test.cpp.
struct Spot { bool ok; Vec3 pos; };
const Spot kSpots[] = {
    { false, {} },                          // 0 : village, aucun bug
    { true, { 11.f, 7.4f, 7.f } },          // 1 : au plafond, coin nord-est derriere le grand mur (gravite)
    { true, { 0.f, 7.4f, 8.45f } },         // 2 : dans le haut du mur nord (gravite, puis clipping au plafond)
    { true, { -1.4f, 6.55f, 3.75f } },      // 3 : au-dessus du gouffre, en haut du pont de rennes du retour (rennes, saut)
    { true, { 1.f, 0.6f, 7.f } },           // 4 : dalle invisible isolee contre le mur nord, un saut a cote du chemin (textures)
    { true, { 1.f, 1.3f, -7.f } },          // 5 : en plein vide : sauter, l'attraper, revenir en arriere
    { true, { 3.f, 7.f, -2.9f } },          // 6 : dans le ciel, au bord du gouffre : y tomber, le monde boucle, se decaler
    { true, { 10.5f, 7.75f, -3.4f } },      // 7 : sur la baie du coin ferme, sous le plafond (miniature + gravite)
    { true, { 2.f, 3.f, 4.25f } },          // 8 : sur le toit du tunnel du tapis (gravite, rennes, ou ascenseur fige)
    { true, { 11.2f, 10.6f, 5.f } },        // 9 : sur le toit, a cote du trou du plafond (gravite, coupee au vol)
    { true, { -3.8f, -4.5f, 4.8f } },       // 10 : sous la bonde du puits (miniature + retour en arriere)
    { true, { 6.f, 7.9f, 6.f } },           // 11 : sous le plafond de la halle aux lasers (figer + gravite)
    { true, { 9.5f, 9.6f, -5.5f } },        // 12 : sur l'ile invisible (gravite, boucle, textures, gravite au vol)
    { true, { -6.5f, -0.3f, 9.6f } },       // 13 : tombe dans la fente du conduit nord (miniature + retour en arriere)
};
constexpr int kSpotCount = (int)(sizeof(kSpots) / sizeof(kSpots[0]));

int current = -1;
bool taken = false;
bool wasNew = false;
bool session[Settings::kMaxSavedLevels] = {};   // trouves pendant la session (comptent aussi en mode jury)

float hash01(int i)
{
    unsigned h = (unsigned)i * 2654435761u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return (float)(h & 0xffff) / 65535.f;
}
}

bool hasBonus(int level) { return level >= 0 && level < kSpotCount && kSpots[level].ok; }

int bonusLevelCount()
{
    int n = 0;
    for (int i = 0; i < kSpotCount && i < levelCount(); ++i) n += kSpots[i].ok;
    return n;
}

const char* bonusName(int level)
{
    static char buf[32];
    std::snprintf(buf, sizeof buf, "corrupt_%02d.dat", level);
    return buf;
}

Vec3 bonusPosition(int level) { return hasBonus(level) ? kSpots[level].pos : Vec3{}; }

void resetBonus(int level)
{
    current = level;
    taken = wasNew = false;
}

bool updateBonus(const World& w)
{
    if (taken || !hasBonus(current)) return false;
    const Vec3& b = kSpots[current].pos;
    const Entity& p = w.player;
    bool touch = std::fabs(p.pos.x - b.x) < p.size.x / 2 + kPickHalf && std::fabs(p.pos.y - b.y) < p.size.y / 2 + kPickHalf
              && std::fabs(p.pos.z - b.z) < p.size.z / 2 + kPickHalf;
    if (touch) taken = true;
    return touch;
}

bool bonusTaken() { return taken; }
void dropBonus() { taken = false; }

bool bonusFinishRun(int level, bool persist)
{
    wasNew = false;
    if (!taken || level != current || level < 0 || level >= Settings::kMaxSavedLevels) return false;
    wasNew = !bonusFound(level);
    session[level] = true;
    if (!persist || settings().bonus[level]) return false;
    settings().bonus[level] = true;
    return true;
}

bool bonusWasNew() { return wasNew; }

bool bonusFound(int level)
{
    if (level < 0 || level >= Settings::kMaxSavedLevels) return false;
    return settings().bonus[level] || session[level];
}

int bonusFoundCount()
{
    int n = 0;
    for (int i = 0; i < levelCount(); ++i) n += hasBonus(i) && bonusFound(i);
    return n;
}

void drawBonus(const World& w, const Camera3D& camera)
{
    if (taken || !hasBonus(current)) return;
    const Vec3& b = kSpots[current].pos;
    const float t = (float)GetTime();
    const int tick = (int)(t * kGlitchRate);
    // Glitch : de temps en temps le fichier saute de quelques cm et change de couleur
    const bool glitch = hash01(tick) > 0.72f;
    Vector3 c = { b.x, b.y + kBob * std::sin(t * 2.2f), b.z };
    if (glitch) {
        c.x += (hash01(tick * 3 + 1) - 0.5f) * 0.12f;
        c.y += (hash01(tick * 5 + 2) - 0.5f) * 0.08f;
    }
    const Color body = glitch ? (hash01(tick * 7) > 0.5f ? kGlitchA : kGlitchB) : kFileColor;
    const float pulse = 0.75f + 0.25f * std::sin(t * 5.f);

    // Lueur a travers les murs : indice discret de la cachette
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    drawGlow(camera, c, 1.3f, ColorAlpha(kFileColor, kXrayAlpha * pulse));
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
    drawGlow(camera, c, 1.1f, ColorAlpha(body, 0.55f * pulse));

    rlPushMatrix();
    rlTranslatef(c.x, c.y, c.z);
    rlRotatef(t * kSpin * RAD2DEG, 0.f, 1.f, 0.f);
    if (!w.texturesVisible) {   // TEXTURE_NOT_FOUND : fil de fer comme le reste du monde
        DrawCubeWires({ 0.f, 0.f, 0.f }, kFileW, kFileH, kFileD, body);
    } else {
        DrawCube({ 0.f, 0.f, 0.f }, kFileW, kFileH, kFileD, body);
        DrawCubeWires({ 0.f, 0.f, 0.f }, kFileW, kFileH, kFileD, ColorBrightness(body, -0.5f));
        // Coin plie et lignes de "texte" (des deux cotes)
        DrawCube({ kFileW / 2 - 0.05f, kFileH / 2 - 0.05f, 0.f }, 0.1f, 0.1f, kFileD + 0.012f, ColorBrightness(body, 0.5f));
        for (int i = 0; i < 4; ++i) {
            float len = 0.12f + 0.1f * hash01(i * 13 + (glitch ? tick : 0));
            DrawCube({ -kFileW / 2 + 0.05f + len / 2, 0.08f - i * 0.075f, 0.f }, len, 0.025f, kFileD + 0.014f, { 20, 40, 30, 255 });
        }
    }
    // Double decale (aberration chromatique) pendant un glitch
    if (glitch) DrawCubeWires({ 0.04f, 0.f, 0.f }, kFileW, kFileH, kFileD, ColorAlpha(kGlitchA, 0.7f));
    rlPopMatrix();
}

void drawBonusIcon(float x, float y, float h, bool found, float alpha)
{
    const float w = h * 0.78f, fold = h * 0.3f;
    const Color c = ColorAlpha(found ? kFileColor : Color{ 120, 125, 145, 255 }, alpha);
    if (found) {
        DrawRectangleV({ x, y + fold }, { w, h - fold }, c);
        DrawRectangleV({ x, y }, { w - fold, fold }, c);
        DrawTriangle({ x + w - fold, y }, { x + w - fold, y + fold }, { x + w, y + fold }, ColorAlpha(WHITE, alpha));
        for (int i = 0; i < 3; ++i)
            DrawRectangleV({ x + w * 0.18f, y + h * (0.45f + i * 0.17f) }, { w * (i == 2 ? 0.4f : 0.64f), h * 0.07f },
                           ColorAlpha({ 20, 50, 35, 255 }, alpha));
    } else {
        DrawLineEx({ x, y }, { x + w - fold, y }, 1.5f, c);
        DrawLineEx({ x + w - fold, y }, { x + w, y + fold }, 1.5f, c);
        DrawLineEx({ x + w, y + fold }, { x + w, y + h }, 1.5f, c);
        DrawLineEx({ x + w, y + h }, { x, y + h }, 1.5f, c);
        DrawLineEx({ x, y + h }, { x, y }, 1.5f, c);
    }
}
