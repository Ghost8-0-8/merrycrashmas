#include "core/game.hpp"
#include "core/particles.hpp"
#include "core/platform.hpp"
#include "core/settings.hpp"
#include "glitches/registry.hpp"
#include "glitches/screen_glitch.hpp"
#include "level/bonus.hpp"
#include "level/level.hpp"
#include "level/npc.hpp"
#include "player/player.hpp"
#include "ui/ui.hpp"
#include "boss/boss.hpp"
#include "ui/santa_call.hpp"
#include "rlgl.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {
// --- Interface ---
constexpr float kIntroBannerDuration = 5.f;   // titre + consigne au debut d'un niveau
// Niveau 0 : contexte affiche tant que le lutin est dehors, dans le village (le chrono attend qu'il entre)
constexpr const char* kStoryTitle = "L'ATELIER DU PERE NOEL EST DEBORDE";
constexpr const char* kStoryText = "Le serveur plante en pleine nuit du 24 et les cadeaux s'empilent : aide les lutins a les livrer !";
constexpr const char* kStoryNote = "ZQSD et souris pour bouger, Espace pour sauter. Le chrono demarre quand tu entres dans l'atelier.";
constexpr float kFallBannerDuration = 2.f;
constexpr int kBannerNoteH = 28;              // px de plus pour la ligne sous le bandeau (bannerNote)
constexpr float kBannerSlide = 0.25f;         // s d'entree du bandeau (glisse depuis la gauche)
constexpr float kCallAfterBanner = 0.4f;      // s : l'appel du Pere Noel attend la fin du bandeau du niveau
const Color kIntroBannerColor = { 0, 0, 120, 255 };
const Color kCrashBannerColor = { 150, 10, 10, 255 };
constexpr float kToastDuration = 1.2f;        // message central "BUG  ON / OFF"
constexpr int kPanelWidth = 330;              // panneau des bugs, a droite
// Panneau des bugs : hauteurs en px (une ligne depliee montre la description)
constexpr int kPanelHeader = 42, kRowShort = 28, kRowLong = 48, kLockedRow = 24, kGaugeH = 36, kFooterH = 24;
constexpr float kFooterTime = 15.f;           // s d'affichage du rappel des touches au debut d'un niveau
constexpr float kRowOpenSpeed = 14.f;         // 1/s, une ligne qui se deplie ou se replie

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
constexpr float kCamDistance = 8.5f;
constexpr float kCamTargetHeight = 1.6f;      // vise au-dessus de la tete : le lutin dans le tiers bas de l'image
// Cadrage : visee decalee sur le cote (le lutin ne masque plus l'objectif) et en avance dans le
// sens de la course (on voit ou on va). Reduits quand la camera est rapprochee par un mur.
constexpr float kCamShoulder = 0.7f;          // m vers la droite de l'ecran
constexpr float kCamLeadTime = 0.22f;         // s d'avance sur la vitesse horizontale
constexpr float kCamLeadMax = 1.4f;           // m
constexpr float kCamLeadSmoothing = 2.5f;     // l'avance se met en place en douceur
constexpr float kMouseSensitivity = 0.003f;
constexpr float kCamSmoothing = 10.f;
constexpr float kCamMargin = 0.25f;           // distance minimale camera / mur, a taille normale (lutin : 0,3)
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
constexpr float kTutorialHintDelay = 25.f;    // ... dans le tutoriel (chronos plus courts)
constexpr float kTensionTime = 10.f;          // s restantes : le chrono s'affole
constexpr float kNewBugBlink = 6.f;           // s de clignotement du bug tout juste debloque
constexpr float kFixedStep = 1.f / 120.f;     // pas de physique
constexpr float kSnapDistance = 1.5f;         // au-dela (teleportation), pas d'interpolation

// --- Camera (suite) ---
constexpr float kCamPullIn = 25.f;            // un mur passe devant : la camera se rapproche vite
constexpr float kCamEaseOut = 3.f;            // ... et revient doucement
constexpr float kFallZoomMax = 1.5f;          // m de recul en chute rapide
constexpr float kCamMaxSpeed = 40.f;          // m/s : au-dela, le lutin a ete teleporte (camera posee net)
constexpr float kAutoPitchRate = 6.f;         // 1/s, tangage automatique qui degage la vue
constexpr float kCamZoomMin = 0.6f, kCamZoomMax = 1.6f;   // molette (x distance)
constexpr float kRecenterTime = 0.3f;         // s pour passer derriere le lutin (clic droit)
constexpr float kIntroHold = 0.4f;            // s de plan d'ensemble au debut d'un niveau...
constexpr float kIntroBlend = 1.1f;           // ... puis s de retour vers le lutin
constexpr float kIntroSkip = 0.35f;           // s de retour quand le joueur bouge

Vector3 toV(Vec3 v) { return { v.x, v.y, v.z }; }

// "Niveau 3" dans le tutoriel, "Histoire 2" ensuite, "Finale" pour l'ecran bleu (majuscules pour les titres)
const char* levelLabel(int index, bool upper = false)
{
    if (levelInfo(index).finale) return upper ? "FINALE" : "Finale";
    if (index < firstStoryLevel()) return TextFormat(upper ? "NIVEAU %d" : "Niveau %d", index);
    return TextFormat(upper ? "HISTOIRE %d" : "Histoire %d", index - firstStoryLevel() + 1);
}

// Delai avant l'indice : court dans le tutoriel, plus long dans le mode histoire
float hintDelay(int index) { return index < firstStoryLevel() ? kTutorialHintDelay : kHintDelay; }

// La camera bute-t-elle en pt ? Pas sur les corps invisibles (cheminees, chemins caches) : la
// camera ne doit pas les trahir. Ni sur les murs exterieurs : vue en coupe, elle recule dehors et le
// mur n'est pas dessine (cutAway, level.cpp). Dehors, elle reste sous le plafond (pas dans le toit).
bool insideSolid(const World& w, Vector3 pt, float margin = kCamMargin)
{
    bool outside = pt.x < w.boundsMin.x || pt.x > w.boundsMax.x || pt.z < w.boundsMin.z || pt.z > w.boundsMax.z;
    if (outside && pt.y > w.boundsMax.y - margin) return true;
    for (const Entity& e : w.entities) {
        if (!e.solid || !e.visible || e.kind == Kind::Reindeer) continue;
        if (std::fabs(pt.x - e.pos.x) < e.size.x / 2 + margin
            && std::fabs(pt.y - e.pos.y) < e.size.y / 2 + margin
            && std::fabs(pt.z - e.pos.z) < e.size.z / 2 + margin
            && !isOuterShell(w, e))
            return true;
    }
    return false;
}

// Rapproche la camera du lutin si un mur se trouve entre les deux
Vector3 unoccluded(const World& w, Vector3 target, Vector3 wanted, float margin = kCamMargin)
{
    constexpr int kSteps = 40;
    auto at = [&](float t) {
        return Vector3{ target.x + (wanted.x - target.x) * t, target.y + (wanted.y - target.y) * t,
                        target.z + (wanted.z - target.z) * t };
    };
    float lo = 0.f;
    for (int i = 1; i <= kSteps; ++i) {
        float t = (float)i / kSteps;
        if (insideSolid(w, at(t), margin)) {
            // Le bord est entre lo et t : affine (distance continue, pas d'a-coups de 17 cm)
            float hi = t;
            for (int k = 0; k < 6; ++k) {
                float m = (lo + hi) / 2;
                if (insideSolid(w, at(m), margin)) hi = m;
                else lo = m;
            }
            return at(lo);
        }
        lo = t;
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
void drawArrow(const Camera3D& cam, Vector3 at, float dir, Color c, float phase, bool nearest)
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
    // Halo lumineux autour de la pointe : additif, n'ecrit pas la profondeur (ne cache pas la fleche)
    Vector3 mid = { (base.x + tip.x) / 2, (base.y + tip.y) / 2, (base.z + tip.z) / 2 };
    drawGlow(cam, mid, 1.6f * k, ColorAlpha(c, nearest ? 0.45f : 0.25f));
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

void drawMarkers(const World& w, const Camera3D& cam)
{
    const Entity* nearest = nearestObjective(w);
    for (const Entity* e : objectives(w)) {
        float dir;
        Vector3 top = objectiveAnchor(*e, dir);
        float phase = e->pos.x * 1.3f + e->pos.z * 0.7f;
        bool isNearest = e == nearest;
        if (e->kind == Kind::Gift) {
            drawArrow(cam, top, 1.f, kGiftColor, phase, isNearest);
            drawRings({ e->pos.x, e->pos.y - e->size.y / 2, e->pos.z }, 0.6f, kGiftColor, phase);
        } else {
            drawArrow(cam, top, dir, kChimneyColor, phase, isNearest);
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

// Texte avec une ombre portee (lisible sur le bois clair et la neige)
void drawShadowed(const char* text, int x, int y, int size, Color c)
{
    int o = size >= 24 ? 2 : 1;
    DrawText(text, x + o, y + o, size, { 0, 0, 0, (unsigned char)(c.a * 0.6f) });
    DrawText(text, x, y, size, c);
}

void drawCentered(const char* text, int y, int size, Color c)
{
    drawShadowed(text, (GetScreenWidth() - MeasureText(text, size)) / 2, y, size, c);
}

// Bords de l'ecran assombris ou teintes (degrade vers le centre sur b px)
void drawVignette(Color edge, int b)
{
    int w = GetScreenWidth(), h = GetScreenHeight();
    Color none = { edge.r, edge.g, edge.b, 0 };
    DrawRectangleGradientV(0, 0, w, b, edge, none);
    DrawRectangleGradientV(0, h - b, w, b, none, edge);
    DrawRectangleGradientH(0, 0, b, h, edge, none);
    DrawRectangleGradientH(w - b, 0, b, h, none, edge);
}

// Icone d'objectif centree sur p : cadeau (boite + ruban) ou cheminee (conduit + fumee)
void drawObjectiveIcon(Vector2 p, bool gift, Color c)
{
    if (gift) {
        DrawRectangle((int)p.x - 8, (int)p.y - 5, 16, 12, c);
        DrawRectangle((int)p.x - 1, (int)p.y - 5, 3, 12, RED);
        DrawRectangle((int)p.x - 9, (int)p.y - 9, 18, 4, c);
    } else {
        DrawRectangle((int)p.x - 6, (int)p.y - 4, 12, 12, c);
        DrawRectangle((int)p.x - 8, (int)p.y - 7, 16, 4, c);
        DrawCircle((int)p.x + 2, (int)p.y - 12, 3, { 200, 200, 210, 200 });
    }
}

// Titre du menu principal : couleurs decalees (rouge / cyan), et de temps en temps
// le titre se decoupe en bandes qui glissent (pas si les flashs sont coupes)
void drawGlitchTitle(const char* text, int y, int size)
{
    int w = GetScreenWidth(), x = (w - MeasureText(text, size)) / 2;
    float t = (float)GetTime();
    DrawText(text, x + 4, y + 5, size, { 0, 0, 0, 120 });
    DrawText(text, x - 3, y, size, { 255, 40, 120, 150 });
    DrawText(text, x + 3, y, size, { 40, 255, 255, 150 });
    if (!settings().screenFlashes || std::fmod(t, 2.7f) > 0.12f) {
        DrawText(text, x, y, size, RAYWHITE);
        return;
    }
    const int bands = 3, bh = size / bands + 1, seed = (int)(t * 25.f);
    for (int i = 0; i < bands; ++i) {
        int dx = (int)((hash01(seed * 7 + i * 13) - 0.5f) * 28.f);
        BeginScissorMode(0, y + i * bh, w, bh);
        DrawText(text, x + dx, y, size, RAYWHITE);
        EndScissorMode();
    }
}

// Texte (ombre) qui tient dans maxW px : la taille baisse d'un cran a la fois, 10 px au minimum
void drawFitted(const char* text, int x, int y, int size, int maxW, Color c)
{
    int s = size;
    while (s > 10 && MeasureText(text, s) > maxW) --s;
    drawShadowed(text, x, y + (size - s) / 2, s, c);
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

// Parcours : niveaux 0 a 8, finale, boss (SANTA.EXE) ; le mode histoire est un bonus, debloque par la finale
int finaleIndex() { return levelCount() - 1; }
bool isStory(int index) { return index >= firstStoryLevel() && index < finaleIndex(); }
// Niveau apres `index` : levelCount() = boss (apres la finale), -1 = fin (derniere histoire)
int nextLevelIndex(int index)
{
    if (index == firstStoryLevel() - 1) return finaleIndex();
    if (index == finaleIndex()) return levelCount();
    return index + 1 < finaleIndex() ? index + 1 : -1;
}

// Position dans le menu Choisir un niveau : en-tete TUTORIEL, niveaux 0-8, finale, boss,
// en-tete MODE HISTOIRE, histoires (index == levelCount() : boss)
int levelSelectRow(int index)
{
    if (index >= levelCount()) return firstStoryLevel() + 2;
    if (index == finaleIndex()) return firstStoryLevel() + 1;
    return index < firstStoryLevel() ? index + 1 : index + 4;
}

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

// --- Fichiers corrompus (level/bonus.hpp) : un bonus cache par niveau, hors objectifs ---
const Color kBonusColor = { 120, 255, 170, 255 };   // vert terminal, comme le fichier en 3D
const Color kBonusLost = { 200, 90, 110, 255 };

// Ecran de fin : sur la ligne des bugs declenches
void drawBonusComplete(int level, bool skipped, int x, int y, Color pale, Color dim)
{
    if (!hasBonus(level)) return;
    const bool got = bonusTaken() && !skipped;
    drawBonusIcon((float)x, (float)y - 1.f, 20.f, got || bonusFound(level));
    const char* text = got ? (bonusWasNew() ? TextFormat("%s recupere !", bonusName(level)) : TextFormat("%s (deja recupere)", bonusName(level)))
                     : bonusFound(level) ? "Fichier corrompu deja recupere" : "Fichier corrompu : pas trouve";
    DrawText(text, x + 24, y, 20, got ? kBonusColor : bonusFound(level) ? pale : dim);
}

// Choisir un niveau : total en haut a droite
void drawBonusTotal(float alpha)
{
    const char* t = TextFormat("Fichiers corrompus : %d / %d", bonusFoundCount(), bonusLevelCount());
    int x = GetScreenWidth() - MeasureText(t, 20) - 20;
    drawBonusIcon((float)x - 26.f, 18.f, 22.f, bonusFoundCount() > 0, alpha);
    DrawText(t, x, 20, 20, ColorAlpha(kBonusColor, alpha));
}

// En jeu : icone et nom du fichier, discrets en bas a gauche (contour gris tant qu'il n'est pas ramasse)
void drawBonusHud(int level)
{
    if (!hasBonus(level)) return;
    const int y = GetScreenHeight() - 32;
    const bool got = bonusTaken();
    drawBonusIcon(14.f, (float)y, 18.f, got, got ? 1.f : 0.6f);
    DrawText(got ? bonusName(level) : "fichier corrompu ?", 36, y + 1, 16, got ? kBonusColor : Color{ 150, 155, 175, 160 });
}
}

void Game::bonusFx()
{
    // Fichier corrompu ramasse : il ne compte qu'a la fin du niveau (finishRun), comme les etoiles
    Vec3 b = bonusPosition(level);
    Burst bits;
    bits.count = 60; bits.color = kBonusColor; bits.color2 = { 255, 0, 200, 255 }; bits.speed = 4.f; bits.spread = 1.f;
    bits.size = 0.07f; bits.life = 0.9f; bits.gravity = 0.f; bits.drag = 2.f; bits.glow = true; bits.jitter = 0.2f;
    particles().burst(toV(b), bits);
    toast("FICHIER CORROMPU RECUPERE", kBonusColor);
    popupText = bonusName(level);
    popupTime = kPopupDuration;
    feedback(0.08f, 0.4f, kBonusColor, 0.2f);
    playSfx(SFX_PICKUP);
    playGlitchSfx(GLITCH_SFX_2, 1.5f);
    TraceLog(LOG_INFO, "BONUS %s ramasse", bonusName(level));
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
    if (Vec3 smin, smax; workshopInterior(smin, smax)) particles().setSnowShelter(toV(smin), toV(smax));   // village : pas dans l'atelier
    shake = flash = popupTime = rewindTime = 0.f;
    camTargetY = world.player.pos.y + kCamTargetHeight;
    spawnFx();
    bannerTitle = TextFormat("%s : %s", levelLabel(index, true), levelInfo(index).name);
    bannerText = levelInfo(index).intro;
    bannerTime = bannerDuration = kIntroBannerDuration;
    bannerColor = kIntroBannerColor;
    bannerNote.clear();
    clockOn = !outsideWorkshop(world);
    if (!clockOn) { bannerTitle = kStoryTitle; bannerText = kStoryText; bannerNote = kStoryNote; }
    toastTime = 0.f;
    camYaw = spawnYaw();   // les niveaux se lisent de gauche (depart) a droite ; le 0 face a l'atelier
    setPlayerFacing(camYaw);   // lutin tourne vers la suite, pas dans le sens de la fin du niveau precedent
    camUp = 1.f;
    camRoll = 0.f;
    hitStop = completeDelay = playTime = aliveTime = stuckTime = 0.f;
    crashes = bugUses = runStars = 0;
    skipped = newRecord = timeWarned = hintShown = false;
    restartHold = 0.f;
    trail.clear();
    ghostRec.reset();   // le fantome du record repart avec le chrono (R, Rejouer, Reessayer)
    dropStaleGhost(index, world.player.pos);   // fantome d'une ancienne version du niveau : ignore
    for (float& v : panelPulse) v = 0.f;
    for (float& v : rowOpen) v = 0.f;
    // Le bug du niveau clignote s'il vient d'etre debloque (pas dans le mode histoire)
    newBugTime = index > 0 && levelInfo(index).bugs > levelInfo(index - 1).bugs ? kNewBugBlink : 0.f;
    accumulator = 0.f;
    renderAlpha = 1.f;
    pendingInput = PlayerInput{};
    camDist = kCamDistance;
    fallZoom = 0.f;
    camSnap = true;   // camera posee a sa place des la premiere image (plus de travelling depuis dehors)
    autoPitch = autoPitchWant = camDip = camDipVel = recenter = introCam = 0.f;
    introSkip = introBlend = false;
    savePrevPositions();
    // Mode jury : la sauvegarde n'est pas touchee, meme si F9 est coupe pendant le niveau (R, Reessayer et
    // Niveau suivant gardent la marque tant qu'on reste au-dela de la progression sauvegardee)
    if (juryMode) juryRun = true;
    else if (index <= settings().maxLevelReached) juryRun = false;
    if (index > settings().maxLevelReached && !juryRun) {
        settings().maxLevelReached = index;
        saveSettings();
    }
}

void Game::play(int index)
{
    // Plan d'ensemble quand on arrive dans un niveau, pas quand on le recommence (R, Reessayer)
    bool restart = index == level
        && (state == GameState::Playing || state == GameState::Paused || state == GameState::Defeat);
    startLevel(index);
    if (!restart && (!captureMode || captureIntro)) introCam = 1.f + kIntroHold / kIntroBlend;
    // Appel du Pere Noel sur l'ecran geant (niveau 0 : a l'entree de l'atelier, voir stepPlaying)
    if (!restart) {
        if (index > 0) santaCallStart(index, levelCount(), std::max(bannerTime, 0.f) + kCallAfterBanner);
        else santaCallStop();
    }
    updateCamera(0.f, world.player.pos);   // camera en place des cette image (dessinee avant la prochaine mise a jour)
    resume();
}

void Game::resume()
{
    state = bossPaused ? GameState::Boss : GameState::Playing;
    bossPaused = false;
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
    if ((int)index >= bugsAvailable() && !isActive(g)) {
        toast("BUG VERROUILLE : termine des niveaux", { 140, 140, 160, 255 });
        return;
    }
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
        toast(TextFormat("%s  OFF", g->name()), { 140, 140, 160, 255 });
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
        toast(TextFormat("%s  ON", g->name()), bugColor(index));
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
    if (bonusTaken()) { dropBonus(); toast("FICHIER CORROMPU PERDU : retourne a sa place", kBonusLost); }
    resetPlayerMotion();
    // Meme orientation qu'au debut du niveau (lutin et camera vers la suite) : on se resitue d'un coup d'oeil.
    // Coupe nette, meme si le depart est tout pres (pas de camera qui tourne autour du lutin)
    camYaw = spawnYaw();
    setPlayerFacing(camYaw);
    camSnap = true;
    spawnFx();
    trail.clear();
    playSfx(SFX_CRASH);
    showBanner(title, text);
}

void Game::showBanner(const char* title, const char* text, bool alarm)
{
    bannerTitle = title;
    bannerText = text;
    bannerNote.clear();
    bannerTime = bannerDuration = kFallBannerDuration;
    bannerColor = alarm ? kCrashBannerColor : kIntroBannerColor;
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
    const GhostRun run = ghostRec.finish(playTime);   // fantome du record (core/ghost.hpp)
    if (newRecord) keepGhost(level, run);             // en memoire, meme en mode jury : la demo le montre
    // Fichier corrompu : compte seulement niveau termine (pas apres F5), pour la session ; sauvegarde hors jury
    const bool bonusSave = !skipped && bonusFinishRun(level, !juryMode && !juryRun);
    if (juryMode || juryRun) return;   // soutenance : la sauvegarde n'est pas touchee
    Settings& st = settings();
    bool save = bonusSave;
    if (int nxt = nextLevelIndex(level); nxt >= 0 && nxt < levelCount() && nxt > st.maxLevelReached) {
        st.maxLevelReached = nxt;   // le niveau suivant est debloque (apres le 8 : la finale)
        save = true;
    }
    if (slot && !skipped) {
        if (st.bestTime[level] <= 0.f || playTime < st.bestTime[level]) {
            st.bestTime[level] = playTime;
            save = true;
            saveGhost(level, run);   // ghost<N>.dat (pas en mode capture)
        }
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

// --- Fantome du record : la meilleure partie du niveau rejouee au meme chrono (course contre son record) ---
namespace {
const Color kGhostColor = { 255, 215, 130, 255 };  // dore pale comme les records : distinct du bleu du retour en arriere
constexpr float kGhostGlow = 0.75f;                // luminosite de la silhouette (melange additif)
constexpr float kGhostNear = 0.6f, kGhostFar = 1.8f;   // m (taille normale) : plus pres du lutin, il s'estompe
constexpr float kGhostRunSpeed = 1.f;              // m/s : au-dela, animation de course
}

void Game::recordGhost()
{
    const Entity& p = world.player;
    GhostFrame f;
    f.pos = p.pos;
    f.facing = playerFacing();
    f.height = p.size.y;
    bool running = p.vel.x * p.vel.x + p.vel.z * p.vel.z > kGhostRunSpeed * kGhostRunSpeed;
    f.flags = (unsigned char)((world.gravity < 0 ? kGhostInverted : 0) | (playerGrounded() ? 0 : kGhostAirborne)
                              | (running ? kGhostRunning : 0));
    ghostRec.record(playTime, f);
}

void Game::drawRecordGhost()
{
    // En jeu et en pause ; pas pendant le crash de fin de niveau (le record vient peut-etre de changer)
    if ((state != GameState::Playing && !levelPaused()) || completeDelay > 0.f || !settings().showGhost) return;
    if (!clockOn) return;   // niveau 0 : le fantome attend que le chrono parte (porte de l'atelier)
    const GhostRun* run = bestGhost(level);
    if (!run) return;
    const float t = playTime - (1.f - renderAlpha) * kFixedStep;   // meme instant que le lutin affiche (interpole)
    const GhostSample s = ghostAt(*run, t);
    const GhostFrame& f = s.frame;
    // Tout pres du lutin : s'estompe (pas de bouillie de deux sprites l'un dans l'autre)
    const Vec3& p = world.player.pos;
    float d = std::sqrt((f.pos.x - p.x) * (f.pos.x - p.x) + (f.pos.y - p.y) * (f.pos.y - p.y)
                        + (f.pos.z - p.z) * (f.pos.z - p.z));
    float scale = std::max(world.player.size.y, f.height) / 1.2f;
    float apart = std::clamp((d / scale - kGhostNear) / (kGhostFar - kGhostNear), 0.f, 1.f);
    float a = kGhostGlow * s.fade * apart * apart * (3.f - 2.f * apart);
    if (a < 0.02f) return;
    GhostPose pose;
    pose.up = (f.flags & kGhostInverted) ? -1.f : 1.f;   // a l'envers si la gravite l'etait a ce moment-la
    pose.height = f.height;
    pose.turned = true;
    pose.facing = f.facing;
    pose.running = (f.flags & kGhostRunning) != 0;
    pose.airborne = (f.flags & kGhostAirborne) != 0;
    pose.vy = s.vy;
    pose.clock = t;
    // Lumiere additive sans ecrire la profondeur (comme les apercus de glitch) : cachee par les murs
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ADDITIVE);
    drawPlayerGhost(world, f.pos, ColorAlpha(kGhostColor, a), pose);
    EndBlendMode();
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
}

void Game::drawGhostHud(int x, int y)
{
    // Sous les etoiles : temps du fantome (pale une fois que le chrono l'a depasse)
    if (!settings().showGhost) return;
    const GhostRun* run = bestGhost(level);
    if (!run) return;
    const Color c = playTime <= run->time ? kGhostColor : kStarOff;
    DrawRectangle(x - 4, y - 2, 232, 24, { 0, 0, 0, 110 });
    // Petit fantome : tete ronde, bas ondule, deux yeux
    const float gx = x + 9.f, gy = y + 8.f;
    DrawCircleV({ gx, gy }, 7.f, c);
    DrawRectangleV({ gx - 7.f, gy }, { 14.f, 7.f }, c);
    for (int i = 0; i < 3; ++i) DrawCircleV({ gx - 4.7f + i * 4.7f, gy + 7.f }, 2.4f, c);
    DrawCircleV({ gx - 2.6f, gy - 1.f }, 1.6f, { 20, 20, 30, 255 });
    DrawCircleV({ gx + 2.6f, gy - 1.f }, 1.6f, { 20, 20, 30, 255 });
    DrawText(TextFormat("Fantome : %s", formatTime(run->time).c_str()), x + 26, y, 18, c);
}

void Game::saveGhostRun(const std::string& path) const
{
    saveGhostFile(path.c_str(), level, ghostRec.finish(playTime));
}

void Game::toast(const char* text, Color c)
{
    toastText = text;
    toastColor = c;
    toastTime = kToastDuration;
    toastLow = bannerTime > 0.f;
}

int Game::playCenterX() const
{
    int w = GetScreenWidth();
    return panelHeight() > 0 ? (w - kPanelWidth - 10) / 2 : w / 2;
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
    if (state == GameState::Playing || levelPaused()) {
        // Surchauffe : l'ecran se brouille de plus en plus, avec des pics une fois dans le rouge
        float h = std::clamp((heat - kHeatGlitchStart) / (1.f - kHeatGlitchStart), 0.f, 1.f);
        g = std::max(g, 0.35f * h);
        if (heat >= kHeatWarning && hash01((int)(GetTime() * 4.f)) > 0.6f) g = std::max(g, 0.7f);
    }
    return std::min(g, 1.f);
}

void Game::updateCamera(float dt, Vec3 p)
{
    // Image precedente melangee au plan d'ensemble : le suivi repart de la vraie camera de suivi
    if (introBlend) { camera.position = followPos; camera.target = followTarget; introBlend = false; }
    // Debut de niveau ou teleportation (retour au depart, monde qui boucle, retour en arriere) :
    // camera posee net a sa place, sans travelling a travers les murs
    float jx = p.x - camFocus.x, jy = p.y - camFocus.y, jz = p.z - camFocus.z;
    float jump = kSnapDistance + kCamMaxSpeed * dt;
    bool snap = camSnap || jx * jx + jy * jy + jz * jz > jump * jump;
    camFocus = p;
    camSnap = false;

    // Camera retournee quand la gravite est inversee
    float targetRoll = world.gravity >= 0 ? 0.f : PI;
    camRoll += (targetRoll - camRoll) * (1.f - std::exp(-6.f * dt));
    camUp = std::cos(camRoll);
    float up = camUp >= 0 ? 1.f : -1.f;

    const Settings& st = settings();
    const bool input = !captureMode && dt > 0.f;   // dt = 0 : mise en place au lancement (play), souris du menu ignoree
    Vector2 md = input ? GetMouseDelta() : Vector2{ 0.f, 0.f };
    float sens = kMouseSensitivity * st.mouseSensitivity;
    camYaw -= md.x * sens * up;
    camPitch += md.y * sens * (st.invertY ? -1.f : 1.f);
    camPitch = std::clamp(camPitch, -0.2f, 1.2f);
    // Molette : zoom. Clic droit (ou molette enfoncee) : la camera passe derriere le lutin
    if (input) {
        camZoom = std::clamp(camZoom - GetMouseWheelMove() * 0.1f, kCamZoomMin, kCamZoomMax);
        if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) || IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE)) recenter = kRecenterTime;
    }
    if (recenter > 0.f) {
        recenter -= dt;
        camYaw += std::remainder(playerFacing() - camYaw, 2.f * PI) * (1.f - std::exp(-12.f * dt));
    }

    // Camera rapprochee quand le lutin est miniature ; marge aux murs a la meme echelle (conduits de 50 cm)
    float scale = std::clamp(world.player.size.y / 1.2f, 0.3f, 1.f);
    float margin = kCamMargin * scale;
    // Recul pendant une grande chute (on voit ou on va tomber)
    float fall = -world.player.vel.y * (world.gravity >= 0 ? 1.f : -1.f);
    float wantZoom = std::clamp((fall - 8.f) / 15.f, 0.f, 1.f) * kFallZoomMax;
    fallZoom += (wantZoom - fallZoom) * (1.f - std::exp(-1.5f * dt));
    if (snap) fallZoom = wantZoom;
    float dist = kCamDistance * camZoom * std::max(scale, 0.4f) + fallZoom * scale;
    if (completeDelay > 0.f) dist *= 0.7f;   // plan de victoire : la camera tourne au plus pres

    float wantedY = p.y + camUp * kCamTargetHeight * scale;
    camTargetY += (wantedY - camTargetY) * (1.f - std::exp(-kCamHeightSmoothing * dt));
    if (snap || std::fabs(wantedY - camTargetY) > 4.f) camTargetY = wantedY;   // teleportation : pas de long travelling
    // Cible hors des solides : dans un conduit (dalle juste au-dessus) ou au debut de la bascule de
    // gravite (cible sous le sol), elle redescend vers le centre du lutin
    // (un peu sous la limite : les rayons de la camera ne doivent pas partir au ras de la dalle)
    Vector3 target = unoccluded(world, toV(p), { p.x, camTargetY, p.z }, margin);
    if (std::fabs(target.y - camTargetY) > 1e-4f) {
        float back = std::min(0.5f * margin, std::fabs(target.y - p.y));
        target.y += target.y > p.y ? -back : back;
    }
    // Visee decalee : sur le cote (epaule) et en avance dans le sens de la course, jamais dans un mur
    {
        const Vec3& v = world.player.vel;
        float lx = v.x * kCamLeadTime, lz = v.z * kCamLeadTime, ll = std::sqrt(lx * lx + lz * lz);
        if (ll > kCamLeadMax) { lx *= kCamLeadMax / ll; lz *= kCamLeadMax / ll; }
        float kl = snap ? 1.f : 1.f - std::exp(-kCamLeadSmoothing * dt);
        camLead.x += (lx * scale - camLead.x) * kl;
        camLead.z += (lz * scale - camLead.z) * kl;
        float room = camDist > 0.f ? std::clamp(camDist / dist, 0.3f, 1.f) : 1.f;   // pres d'un mur : on recentre
        float sh = kCamShoulder * scale * room * up;   // gravite inversee : l'ecran est en miroir
        Vector3 offset = { camLead.x * room - std::cos(camYaw) * sh, 0.f, camLead.z * room + std::sin(camYaw) * sh };
        target = unoccluded(world, target, { target.x + offset.x, target.y, target.z + offset.z }, margin);
    }
    bool targetFree = !insideSolid(world, target, margin);   // faux : lutin dans un mur (clipping)

    // Distance libre derriere la cible pour un tangage donne
    auto dirAt = [&](float pitch) {
        return Vector3{ -std::sin(camYaw) * std::cos(pitch), camUp * std::sin(pitch), -std::cos(camYaw) * std::cos(pitch) };
    };
    auto freeAt = [&](float pitch) {
        Vector3 d = dirAt(pitch);
        Vector3 f = unoccluded(world, target, { target.x + d.x * dist, target.y + d.y * dist, target.z + d.z * dist }, margin);
        return std::sqrt((f.x - target.x) * (f.x - target.x) + (f.y - target.y) * (f.y - target.y)
                         + (f.z - target.z) * (f.z - target.z));
    };
    // Vue bouchee au tangage du joueur : on essaie a plat (enfilade d'un conduit, sol pendant la bascule),
    // plus bas, ou par-dessus (piece fermee). Il faut liberer 30 cm de plus ; le choix precedent est garde
    // s'il reste bon (pas de va-et-vient).
    float want = 0.f, base = targetFree ? freeAt(camPitch) : dist;
    if (base < 0.6f * dist) {
        float best = base + 0.3f;
        for (float c : { camPitch + autoPitchWant, 0.f, camPitch - 0.35f, camPitch + 0.5f }) {
            c = std::clamp(c, -0.25f, 1.3f);
            bool kept = autoPitchWant != 0.f && std::fabs(c - camPitch - autoPitchWant) < 1e-3f;
            float f = freeAt(c) + (kept ? 0.2f : 0.f);
            if (f > best) { best = f; want = c - camPitch; }
        }
    }
    autoPitchWant = want;
    autoPitch += (want - autoPitch) * (snap ? 1.f : 1.f - std::exp(-kAutoPitchRate * dt));

    // Distance libre derriere le lutin : rapprochement rapide, eloignement doux.
    // Lutin dans un mur (clipping) : la distance reste ce qu'elle etait, au lieu de tomber a 0
    float freeDist = targetFree ? freeAt(camPitch + autoPitch) : (camDist > 0.f ? camDist : dist);
    if (targetFree && autoPitch != want) {
        // Le tangage en transition est plus bouche que le bon (entree dans un conduit, bascule) : on
        // passe tout de suite au bon, le lissage de la position adoucit le changement
        float f = freeAt(camPitch + want);
        if (f > freeDist + 0.3f) { autoPitch = want; freeDist = f; }
    }
    Vector3 dir = dirAt(camPitch + autoPitch);
    float dirX = dir.x, dirY = dir.y, dirZ = dir.z;
    if (camDist <= 0.f || snap) camDist = freeDist;
    float rate = freeDist < camDist ? kCamPullIn : kCamEaseOut;
    camDist += (freeDist - camDist) * (1.f - std::exp(-rate * dt));
    camDist = std::min(camDist, freeDist + 0.05f);   // jamais derriere le mur
    Vector3 wanted = { target.x + dirX * camDist, target.y + dirY * camDist, target.z + dirZ * camDist };
    float k = snap ? 1.f : 1.f - std::exp(-kCamSmoothing * dt);
    camera.position.x += (wanted.x - camera.position.x) * k;
    camera.position.y += (wanted.y - camera.position.y) * k;
    camera.position.z += (wanted.z - camera.position.z) * k;
    // Le retard du lissage ne doit pas faire passer la camera dans l'arete d'un pilier, ni laisser un mur
    // entre elle et le lutin (sortie d'un conduit : sinon travelling a travers la cloison)
    if (targetFree) camera.position = unoccluded(world, target, camera.position, 0.5f * margin);
    camera.target = target;
    // Roulis : le haut de la camera tourne autour de l'axe de visee (jamais nul)
    float sr = std::sin(camRoll);
    camera.up = { -std::cos(camYaw) * sr, camUp, std::sin(camYaw) * sr };

    // Plongeon a l'atterrissage : ressort amorti (applique a la camera de rendu, dans draw)
    camDipVel += (-120.f * camDip - 14.f * camDipVel) * dt;
    camDip += camDipVel * dt;
    if (snap) camDip = camDipVel = 0.f;

    // Secousse : bruit lisse (sommes de sinus), amplitude en shake^2. L'image tremble surtout en rotation
    // (la cible bouge, la camera tres peu) : collee a un mur, elle ne passe pas au travers
    shake = std::max(0.f, shake - kShakeDecay * dt);
    if (shake > 0.f) {
        float t = (float)GetTime() * 25.f, a = shake * shake * kShakeAmplitude * settings().shakeIntensity;
        a *= std::min(1.f, camDist / 3.f);   // camera proche : meme rotation, pas plus
        Vector3 off = { a * (std::sin(t) + 0.5f * std::sin(t * 2.3f + 1.f)) / 1.5f,
                        a * (std::sin(t * 1.3f + 2.f) + 0.5f * std::sin(t * 3.1f)) / 1.5f,
                        a * (std::sin(t * 0.9f + 4.f) + 0.5f * std::sin(t * 2.7f + 3.f)) / 1.5f };
        camera.position = { camera.position.x + off.x * 0.15f, camera.position.y + off.y * 0.15f,
                            camera.position.z + off.z * 0.15f };
        camera.target = { camera.target.x + off.x * 0.65f, camera.target.y + off.y * 0.65f, camera.target.z + off.z * 0.65f };
    }

    // Plan d'ensemble du debut de niveau : toute la piece (cheminees et fleches) vue de dehors, cote
    // depart (vue en coupe), puis glissement vers la camera de suivi. Le jeu tourne normalement.
    if (introCam > 0.f) {
        // Glitch (ou fondu) de transition encore a l'ecran : le plan d'ensemble attend qu'il se dissipe
        if (introSkip || (!screenGlitchActive() && !transit.visible()))
            introCam = std::max(0.f, introCam - dt / (introSkip ? kIntroSkip : kIntroBlend));
        float s = std::min(introCam, 1.f), b = s * s * (3.f - 2.f * s);
        Vector3 lo = toV(world.boundsMin), hi = toV(world.boundsMax);
        float h = hi.y - lo.y;
        Vector3 look = { 0.5f * (lo.x + hi.x), lo.y + 0.3f * h, 0.5f * (lo.z + hi.z) };
        Vector3 pose = { lo.x - 4.f, lo.y + 0.85f * h, look.z };
        Vector3 seen = unoccluded(world, look, pose, 0.3f);
        // Dehors bouche par une cloison (histoire 4) : pas de plan d'ensemble, le glissement vers le lutin
        // traverserait les murs et les lasers
        if (std::fabs(seen.x - pose.x) + std::fabs(seen.y - pose.y) + std::fabs(seen.z - pose.z) > 0.1f) {
            introCam = 0.f;
            return;
        }
        followPos = camera.position;
        followTarget = camera.target;
        introBlend = true;
        camera.position = { followPos.x + (pose.x - followPos.x) * b, followPos.y + (pose.y - followPos.y) * b,
                            followPos.z + (pose.z - followPos.z) * b };
        camera.target = { followTarget.x + (look.x - followTarget.x) * b, followTarget.y + (look.y - followTarget.y) * b,
                          followTarget.z + (look.z - followTarget.z) * b };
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
        ghost.life = 0.35f + 0.5f * (aliveTime - s.first) / kTrailSeconds;   // le chemin s'efface du plus recent au plus ancien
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
    // Poussiere posee sur le sol (les cubes ne s'enfoncent pas dedans)
    Vector3 ground = { feet.x, feet.y + up * 0.07f * scale, feet.z };
    Burst dust;
    dust.color = { 210, 205, 220, 200 }; dust.color2 = { 160, 150, 170, 160 };
    dust.dir = { 0.f, up, 0.f }; dust.gravity = -1.5f; dust.drag = 4.f; dust.jitter = 0.2f * scale;
    dust.size = 0.12f * scale;
    // Anneau de poussiere a plat qui part du bord des pieds : n bouffees d'une particule reparties en cercle
    auto dustRing = [&](int n, float speed, float drag, float life) {
        Burst ring;
        ring.count = 1; ring.color = { 235, 225, 210, 170 }; ring.color2 = { 190, 180, 170, 150 };
        ring.spread = 0.15f; ring.speed = speed; ring.drag = drag; ring.gravity = -0.8f; ring.life = life;
        ring.size = 0.13f * scale;
        float r0 = p.size.x * 0.4f;
        for (int i = 0; i < n; ++i) {
            float a = (i + GetRandomValue(-40, 40) / 100.f) * 2.f * PI / n;
            ring.dir = { std::cos(a), 0.15f * up, std::sin(a) };
            particles().burst({ ground.x + std::cos(a) * r0, ground.y, ground.z + std::sin(a) * r0 }, ring);
        }
    };
    if (ev.jumped) {
        dustRing(6, 2.f * scale, 5.f, 0.35f);
        dust.count = 2; dust.speed = 1.5f * scale; dust.spread = 0.3f; dust.life = 0.4f; dust.jitter = 0.1f * scale;
        particles().burst(ground, dust);
    }
    if (ev.landed) {
        float k = std::min(1.f, ev.impact / 20.f);
        dustRing(8 + (int)(8 * k), (2.5f + 4.f * k) * scale, 5.f, 0.45f);
        if (ev.impact > 9.f) addShake(std::min(0.5f, (ev.impact - 9.f) / 30.f));
        if (ev.impact > 5.f) camDipVel -= up * std::min(3.f, ev.impact * 0.2f) * settings().shakeIntensity;   // plongeon
    }
    if (ev.footstep) {
        dust.count = 2; dust.speed = 1.2f * scale; dust.spread = 0.6f; dust.life = 0.35f;
        particles().burst(ground, dust);
    }
    if (ev.skid) {   // demi-tour en pleine course : gerbe de poussiere dans le sens de la glissade
        Burst skid = dust;
        skid.count = 6; skid.dir = { ev.skidDir.x, 0.4f * up, ev.skidDir.z }; skid.spread = 0.4f;
        skid.speed = 3.f * scale; skid.life = 0.4f; skid.jitter = 0.1f * scale;
        particles().burst(ground, skid);
    }
    if (ev.bonk) {   // tete cognee : etincelles qui retombent du plafond
        Burst sparks;
        sparks.count = 6; sparks.color = { 255, 230, 90, 255 }; sparks.color2 = WHITE; sparks.glow = true;
        sparks.dir = { 0.f, -up, 0.f }; sparks.spread = 0.9f; sparks.speed = 3.f * scale; sparks.life = 0.35f;
        sparks.size = 0.08f * scale; sparks.gravity = 6.f; sparks.drag = 3.f;
        particles().burst({ feet.x, feet.y + up * p.size.y, feet.z }, sparks);
        addShake(0.06f);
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
    // Assez bas et vise vers le fond pour montrer le decor (sapin, cheminees, fenetres) plutot que la moquette
    float h = levelInfo(level).height;
    camera.target = { 0.f, h * 0.3f, -2.f };
    camera.position = { std::sin(angle) * 7.5f, h * 0.55f, std::cos(angle) * 5.f };
    camera.up = { 0.f, 1.f, 0.f };
}

void Game::updatePlaying(float dt)
{
    santaCallUpdate(dt, IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_TAB));   // appel du Pere Noel
    if (completeDelay > 0.f) {
        // Crash anime de fin de niveau : ralenti, puis ecran bleu
        completeDelay -= dt;
        particles().update(dt * 0.35f, world.gravity >= 0 ? 1.f : -1.f, false);
        popupTime = std::max(0.f, popupTime - dt);   // "Toutes les cheminees !" monte et s'efface (pas fige)
        camYaw += 2.4f * dt;   // plan de victoire : la camera tourne autour du lutin (temps reel)
        if (introCam > 0.f) { introSkip = true; introCam = std::min(introCam, 1.f); }   // F5 pendant le plan d'ensemble
        updateCamera(dt * 0.35f, world.player.pos);
        float crash = 1.f - std::max(0.f, completeDelay) / kCompleteDelay;   // le crash s'aggrave
        fxGlitch = std::max(fxGlitch, 0.3f + 0.7f * crash);
        if (completeDelay <= 0.f) {
            openMenu(GameState::LevelComplete);
            // Avant la finale : la voix de SANTA.EXE ("Ho, ho, ho. Joie, joie, joyeux Noel") au lieu de "bug ajoute"
            if (nextLevelIndex(level) == finaleIndex()) playVoice(VOICE_LAST_LEVEL);
            else playLevelUp();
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
        transitionTo(Go::Restart);
        restartHold = -1.f;   // toujours enfonce : pas de second redemarrage avant de relacher
        return;
    }

    // Bugs debloques : actives / coupes a volonte
    bool bugKey = false;
    for (int k = 0; k < 9; ++k)
        if (IsKeyPressed(KEY_ONE + k)) { toggleGlitch(k); bugKey = true; }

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
    // Plan d'ensemble : toute commande ramene vite la camera au lutin (souris ignoree a la premiere
    // image, le curseur vient d'etre capture)
    if (introCam > 0.f && !introSkip) {
        Vector2 md = captureMode ? Vector2{ 0.f, 0.f } : GetMouseDelta();
        bool mouse = introCam < 1.f + (kIntroHold - 0.1f) / kIntroBlend && md.x * md.x + md.y * md.y > 4.f;
        if (mouse || bugKey || in.fwd != 0.f || in.side != 0.f || in.jumpPressed || in.interact) {
            introSkip = true;
            introCam = std::min(introCam, 1.f);
        }
    }
    // Contexte du village : reste affiche tant que le lutin est dehors
    if (bannerTime > 0.f) bannerTime = !clockOn && !bannerNote.empty() ? std::max(bannerTime - dt, 1.f) : bannerTime - dt;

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
    toastTime = std::max(0.f, toastTime - dt);
    // Surchauffe : le lutin fume de plus en plus (le joueur le regarde, pas le panneau)
    heatSmoke -= dt;
    if (heat > 0.5f && heatSmoke <= 0.f && !world.frozen) {
        heatSmoke = 0.12f - 0.08f * heat;
        const Entity& p = world.player;
        float up = world.gravity >= 0 ? 1.f : -1.f;
        Burst smoke;
        smoke.count = 1 + (int)(3.f * heat);
        smoke.color = { 110, 110, 120, 170 }; smoke.color2 = { 255, 150, 60, 170 };
        smoke.dir = { 0.f, up, 0.f }; smoke.spread = 0.35f; smoke.speed = 1.4f; smoke.size = 0.12f * p.size.y / 1.2f;
        smoke.life = 0.6f; smoke.gravity = -2.f; smoke.drag = 1.5f; smoke.jitter = 0.15f;
        particles().burst({ p.pos.x, p.pos.y + up * p.size.y / 2, p.pos.z }, smoke);
    }
    rewindTime = std::max(0.f, rewindTime - dt);
    newBugTime = std::max(0.f, newBugTime - dt);
    for (float& v : panelPulse) v = std::max(0.f, v - dt * 2.5f);
    for (int i = 0; i < 16; ++i)
        rowOpen[i] += ((panelRowOpen(i) ? 1.f : 0.f) - rowOpen[i]) * (1.f - std::exp(-kRowOpenSpeed * dt));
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
    // Niveau 0 : le chrono part quand le lutin entre dans l'atelier, avec la consigne du niveau
    if (!clockOn && !outsideWorkshop(world)) {
        clockOn = true;
        if (bannerTime > 0.f) {
            bannerTitle = TextFormat("%s : %s", levelLabel(level, true), levelInfo(level).name);
            bannerText = levelInfo(level).intro;
            bannerNote.clear();
            bannerTime = bannerDuration = kIntroBannerDuration;
        }
        // Le Pere Noel appelle depuis la salle des serveurs, une fois la consigne lue
        santaCallStart(level, levelCount(), std::max(bannerTime + kCallAfterBanner, 0.8f));
    }
    // Chrono et compte a rebours : seulement une fois la porte de l'atelier franchie (niveau 0)
    if (clockOn) {
        world.timeLeft -= dt;
        playTime += dt;
    }
    aliveTime += dt;
    stuckTime += dt;
    Vector3 before = toV(world.player.pos);
    for (int i = 0; i < bugsAvailable(); ++i) glitches[i]->tick(world, dt);
    for (Glitch* g : active) g->update(world, dt);
    bool crushed = updateMovers(world, dt);
    PlayerEvents ev = updatePlayer(world, dt, pendingInput);
    playerFx(ev);
    if (updateBonus(world)) bonusFx();   // fichier corrompu (level/bonus.hpp)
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
    trail.push_back({ aliveTime, after });
    while (!trail.empty() && aliveTime - trail.front().first > kTrailSeconds) trail.pop_front();
    if (clockOn) recordGhost();   // le fantome part de la porte, comme le chrono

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
        bannerTime = bannerDuration = kIntroBannerDuration;   // les deux : sinon le bandeau ne glisse qu'au bout de 3 s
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
    // Pause du boss : gardee pour ses sous-menus (Parametres, Comment jouer), oubliee ailleurs
    if (s != GameState::Paused && s != GameState::Settings && s != GameState::Controls) bossPaused = false;
    state = s;
    EnableCursor();
    SetMouseCursor(MOUSE_CURSOR_DEFAULT);   // la main des liens des credits
    menu.clear();
    Settings& st = settings();
    switch (s) {
    case GameState::MainMenu: {
        int cont = continueLevel();
        if (cont > 0) menu.button(ID_CONTINUE, TextFormat("Continuer  (%s)", levelLabel(cont)));   // rien a continuer au premier lancement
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
        menu.compact(std::min(Menu::kTightItemH, (GetScreenHeight() / 2 + 170) / (levelCount() + 4)));
        menu.header("TUTORIEL");
        {
            auto levelButton = [&](int i) {
                menu.button(ID_LEVEL_0 + i,
                            isUnlocked(i) ? TextFormat("%s - %s", levelLabel(i), levelInfo(i).name)
                                          : TextFormat("%s - ???", levelLabel(i)),
                            isUnlocked(i));
            };
            for (int i = 0; i < firstStoryLevel(); ++i) levelButton(i);
            levelButton(finaleIndex());
            // Combat contre SANTA.EXE : rejouable une fois la finale terminee (ID_LEVEL_0 + levelCount())
            menu.button(ID_LEVEL_0 + levelCount(), bossUnlocked() ? "Boss - SANTA.EXE" : "Boss - ???", bossUnlocked());
            menu.header("MODE HISTOIRE  (BONUS)");
            for (int i = firstStoryLevel(); i < finaleIndex(); ++i) levelButton(i);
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
        menu.toggle("Eclairage", &st.lighting);
        menu.slider("Secousses", &st.shakeIntensity, 0.f, 1.f, 0.1f);
        menu.toggle("Flashs et clignotements", &st.screenFlashes);
        menu.toggle("Fantome du record", &st.showGhost);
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
        if (!bossPaused) {   // boss : ni indice ni niveau a recommencer
            menu.button(ID_HINT, "Voir / cacher l'indice");
            menu.button(ID_RESTART, "Recommencer  (R maintenu)");
        }
        menu.button(ID_SETTINGS, "Parametres");
        menu.button(ID_CONTROLS, "Comment jouer");
        menu.button(ID_MAIN_MENU, "Menu principal");
        menu.button(ID_QUIT, "Quitter le jeu");
        break;
    case GameState::LevelComplete:
        completeTime = GetTime();   // les etoiles apparaissent une a une
        starsShown = 0;
        // Apres l'histoire 4 : la finale ; apres la finale : boss (Tache 3) puis victoire
        {
            int nxt = nextLevelIndex(level);
            menu.button(ID_NEXT_LEVEL, nxt < 0 ? "Terminer" : nxt >= levelCount() ? "Continuer"
                                       : nxt == finaleIndex() ? "Affronter l'ecran bleu" : "Niveau suivant");
        }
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
    if (id >= ID_LEVEL_0) { transitionTo(Go::Level, id - ID_LEVEL_0); return; }
    switch (id) {
    case ID_CONTINUE: transitionTo(Go::Level, continueLevel()); break;
    case ID_NEW_GAME: transitionTo(Go::Level, 0); break;
    case ID_LEVEL_SELECT: openMenu(GameState::LevelSelect); break;
    case ID_SETTINGS: openMenu(GameState::Settings); break;
    case ID_CONTROLS: openMenu(GameState::Controls); break;
    case ID_CREDITS: openMenu(GameState::Credits); break;
    case ID_QUIT: quitRequested = true; break;
    case ID_RESUME: resume(); break;
    case ID_RESTART: transitionTo(Go::Restart); break;
    case ID_MAIN_MENU: transitionTo(Go::MainMenu); break;
    case ID_NEXT_LEVEL:   // derniere histoire : fin du bonus, retour au menu
        if (nextLevelIndex(level) < 0) transitionTo(Go::MainMenu);
        else nextLevel();
        break;
    case ID_REPLAY: transitionTo(Go::Replay); break;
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

bool Game::levelDone(int index) const { return bestTime(index) > 0.f || bestStars(index) > 0; }

bool Game::isUnlocked(int index) const
{
    if (juryMode) return true;
    const int reached = settings().maxLevelReached;
    if (index == finaleIndex()) return reached >= firstStoryLevel();   // niveau 8 termine
    if (isStory(index)) return levelDone(finaleIndex()) && (index == firstStoryLevel() || levelDone(index - 1));
    return index <= reached;
}

int Game::continueLevel() const
{
    const int reached = settings().maxLevelReached;
    if (reached < firstStoryLevel()) return std::min(reached, firstStoryLevel() - 1);
    if (!levelDone(finaleIndex())) return finaleIndex();
    for (int i = firstStoryLevel(); i < finaleIndex(); ++i)   // bonus : premiere histoire pas encore terminee
        if (isUnlocked(i) && !levelDone(i)) return i;
    return finaleIndex();
}

bool Game::bossUnlocked() const
{
    return juryMode || bestTime(levelCount() - 1) > 0.f || bestStars(levelCount() - 1) > 0;
}

void Game::nextLevel() { transitionTo(Go::NextLevel); }

void Game::transitionTo(Go action, int index)
{
    if (transit.waiting()) return;   // double clic : seule la premiere action compte
    int target = action == Go::Level ? index : action == Go::NextLevel ? nextLevelIndex(level) : level;
    // Carte de titre facon demarrage de serveur : niveau et nom, ou ce qui se charge ; rien pour un recommencement
    std::string title, sub;
    Transition::Speed speed = Transition::Speed::Level;
    if (action == Go::Restart) {
        speed = Transition::Speed::Restart;
    } else if (action == Go::MainMenu) {
        speed = Transition::Speed::Menu;
        title = "CHARGEMENT";
        sub = "MENU PRINCIPAL";
    } else if (target >= levelCount()) {   // apres la finale : boss (Tache 3) puis victoire, le serveur redemarre
        title = "REDEMARRAGE";
        sub = "SERVEUR DU PERE NOEL";
    } else {
        if (action == Go::Replay) speed = Transition::Speed::Menu;
        title = TextFormat("%s  %s", action == Go::Replay ? "REDEMARRAGE" : "CHARGEMENT", levelLabel(target, true));
        sub = TextToUpper(levelInfo(target).name);
    }
    if (!transit.start(speed, title, sub)) return;
    goAction = action;
    goLevel = target;
}

void Game::runTransition()
{
    switch (goAction) {
    case Go::Level:
        if (goLevel >= levelCount()) {   // Choisir un niveau > Boss : salle de la finale, puis SANTA.EXE
            startLevel(levelCount() - 1);
            goToNextLevel();
            break;
        }
        [[fallthrough]];
    case Go::Replay:
    case Go::Restart:
        play(goLevel);   // plan d'ensemble sauf pour un recommencement (etat du clic : jeu, pause, defaite)
        restartHold = -1.f;   // R encore enfonce : pas de second redemarrage avant de le relacher
        break;
    case Go::NextLevel: goToNextLevel(); break;
    case Go::MainMenu:
        santaCallStop();
        startLevel(0);
        openMenu(GameState::MainMenu);
        break;
    }
    if (captureMode) EnableCursor();   // capture : la souris n'est jamais capturee (comme captureStart)
}

void Game::goToNextLevel()
{
    if (int nxt = nextLevelIndex(level); nxt >= 0 && nxt < levelCount()) play(nxt);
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
    // Finale : boss.ogg ; combat contre SANTA.EXE : epicboss.ogg (les deux glitchent)
    bool santaExe = state == GameState::Boss || bossPaused;
    int track = santaExe ? MUSIC_SANTA_EXE : levelInfo(level).finale ? MUSIC_BOSS : MUSIC_GAME;
    setMusicPaused(state == GameState::Paused || fromPause);   // pause : la musique s'arrete aussi
    updateMusic(inGame ? track : state == GameState::Victory ? MUSIC_VICTORY : MUSIC_MENU, dt);   // avant le plafonnement : vrai temps ecoule

    if (dt > 0.1f) dt = 0.1f;   // pas de tunnel a travers les murs apres un lag
    camera.fovy = settings().fov;
    if (state != GameState::Paused) updateFx(dt);   // en pause, tout est fige

    if (IsKeyPressed(KEY_F11)) {
        settings().fullscreen = !settings().fullscreen;
        applySettings();
        saveSettings();
    }
    // F8 (test) : combat contre SANTA.EXE directement, depuis un menu ou une partie
    if (IsKeyPressed(KEY_F8) && !transit.waiting()) {
        TraceLog(LOG_INFO, "GAME F8 : boss SANTA.EXE");
        transitionTo(Go::Level, levelCount());
        return;
    }
    // Mode jury (soutenance) : tous les niveaux ouverts pour la session, la sauvegarde n'est pas touchee.
    // Ignore tant qu'une transition attend : un niveau verrouille choisi en jury serait sinon sauvegarde
    if (IsKeyPressed(KEY_F9) && !transit.waiting()) {
        juryMode = !juryMode;
        TraceLog(LOG_INFO, "GAME mode jury %s", juryMode ? "active" : "coupe");
        if (state == GameState::MainMenu || state == GameState::LevelSelect) {
            openMenu(state);   // reconstruit la liste (niveaux deverrouilles)
        }
    }

    // Transition (niveau suivant, lancement, recommencement, menu principal) : l'action a lieu au pic du
    // glitch (ou au noir du fondu), tout est fige avant
    updateScreenGlitch(dt);
    if (transit.update(dt)) runTransition();
    if (transit.waiting()) return;

    switch (state) {
    case GameState::Playing:
        updatePlaying(dt);
        return;

    case GameState::Boss:
        if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_P)) {   // pause : le boss (Tache 3) n'est plus mis a jour
            bossPaused = true;
            openMenu(GameState::Paused);
            return;
        }
        // Les bugs marchent aussi contre SANTA.EXE (fige, plafond, murs...), sans surchauffe
        for (int k = 0; k < 9; ++k)
            if (IsKeyPressed(KEY_ONE + k)) toggleGlitch(k);
        for (int i = 0; i < bugsAvailable(); ++i) glitches[i]->tick(world, dt);
        for (Glitch* g : active) g->update(world, dt);
        updatePlayer(world, dt, readPlayerInput(camYaw, camUp < 0));
        if (isOutOfLevel(world)) {
            // Sorti de la salle (miniature par un conduit, gravite) : retour au depart, le patch reste en main
            // (respawnPlayer le reposerait sur la pile, et le boss n'aurait plus assez de patchs)
            bool patch = world.carryingGift;
            world.carryingGift = false;
            respawnPlayer(world);
            world.carryingGift = patch;
            spawnFx();
        }
        updateNpcs(world, dt);   // lutins de la salle : regard et bulles (astuces contre SANTA.EXE)
        updateCamera(dt, world.player.pos);
        bossUpdate(world, dt);
        particles().update(dt, world.gravity >= 0 ? 1.f : -1.f, world.frozen);   // neige et etincelles du combat
        if (bossDone()) {
            stopAllGlitches();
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
            if (a >= 0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) openLink(kAuthors[a].url);
        }
        // Menu qui vient d'apparaitre sous l'effet de transition : pas encore cliquable (double clic)
        if (transit.visible()) return;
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
        "Molette : zoom",                 "Clic droit : camera derriere",
    };
    int x0 = GetScreenWidth() / 2 - 300;
    for (int i = 0; i < (int)(sizeof(lines) / sizeof(lines[0])); ++i)
        DrawText(lines[i], x0 + (i % 2) * 330, y + 168 + (i / 2) * 30, 20, SKYBLUE);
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
    drawBonusComplete(level, skipped, x0 + 250, ly + 4, pale, dim);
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
    const int nxt = nextLevelIndex(level);
    if (nxt < 0) {   // derniere histoire (bonus)
        DrawText("MODE HISTOIRE TERMINE", x1, ry, 24, GOLD);
        ry += 38;
        ry += 8 + drawWrapped("Tous les tests du serveur sont passes. Il ne reste plus un seul bug.", x1, ry, colW, 26, RAYWHITE);
        drawWrapped("Le Pere Noel t'embauche. En CDI. Meme le 25.", x1, ry, colW, 22, SKYBLUE);
        return;
    }
    if (nxt == finaleIndex()) {
        DrawText("DERNIER TEST REUSSI", x1, ry, 24, GOLD);
        ry += 38;
        ry += drawWrapped("Le serveur central ne repond plus...", x1, ry, colW, 26, RAYWHITE);
        ry += 8 + drawWrapped("Un ecran bleu geant bloque la tournee.", x1, ry + 8, colW, 22, SKYBLUE);
        ry += 8 + drawWrapped("Le Pere Noel compte sur toi.", x1, ry, colW, 22, SKYBLUE);
        drawWrapped("FINALE : livre ses cheminees, puis fais-le planter pour de bon.", x1, ry + 8, colW, 20, GOLD);
        return;
    }
    if (levelInfo(nxt).bugs <= levelInfo(level).bugs) {
        // Pas de nouveau bug : test suivant du mode histoire
        DrawText("TEST SUIVANT", x1, ry, 24, GOLD);
        ry += 38;
        ry += 8 + drawWrapped(TextFormat("%s : %s", levelLabel(nxt), levelInfo(nxt).name), x1, ry, colW, 30, RAYWHITE);
        drawWrapped(levelInfo(nxt).intro, x1, ry, colW, 20, SKYBLUE);
        return;
    }
    int unlocked = levelInfo(nxt).bugs - 1;   // bug debloque pour le niveau suivant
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
    // Echap ne fait quelque chose que la ou handleMenu le traite (pause, sous-menus)
    menu.showBackHint(state == GameState::Paused || state == GameState::LevelSelect || state == GameState::Settings
                      || state == GameState::Controls || state == GameState::Credits);
    switch (state) {
    case GameState::MainMenu:
        drawOverlay({ 10, 20, 40, 170 });
        drawGlitchTitle("MERRY CRASH MASS", h / 2 - 268, 80);
        drawCentered("Le serveur du Pere Noel plante. Sers-toi de ses bugs.", h / 2 - 170, 20, GOLD);
        menu.draw(h / 2 - 110);
        {
            const char* jam = "Game Jam Epitech 2026";
            DrawText(jam, GetScreenWidth() - MeasureText(jam, 20) - 14, h - 32, 20, { 150, 150, 170, 200 });
        }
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
            if (!isUnlocked(i)) {
                drawLock((int)r.x + 14, (int)cy - 10, ColorAlpha({ 110, 110, 120, 255 }, a));
                continue;
            }
            int got = bestStars(i);
            for (int s = 0; s < 3; ++s)
                drawStar({ r.x + r.width + 32.f + s * 24.f, cy }, 9.f, ColorAlpha(s < got ? kStarGold : kStarOff, a), s < got);
            float best = bestTime(i);
            if (best > 0.f) DrawText(formatTime(best).c_str(), (int)(r.x + r.width + 104.f), (int)cy - 9, 18, ColorAlpha(RAYWHITE, a));
            if (hasBonus(i)) drawBonusIcon(r.x + r.width + 190.f, cy - 9.f, 18.f, bonusFound(i), a);   // fichier corrompu
        }
        if (!bossUnlocked()) {   // boss : cadenas tant que la finale n'est pas terminee
            Rectangle r = menu.itemRect(levelSelectRow(levelCount()));
            if (r.width > 0.f) drawLock((int)r.x + 14, (int)(r.y + r.height / 2.f) - 10, ColorAlpha({ 110, 110, 120, 255 }, a));
        }
        drawBonusTotal(a);
        break;
    }
    case GameState::Settings:
        drawOverlay({ 10, 20, 40, 200 });
        drawCentered("PARAMETRES", h / 2 - 280, 48, RAYWHITE);
        // Lignes resserrees si besoin pour tenir en 720 px, aide comprise (refait a chaque image : plein ecran bascule)
        menu.fit(h / 2 + 145);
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
        if (bossPaused) {
            drawCentered("Combat final contre le serveur", h / 2 - 232, 22, GOLD);
            menu.draw(h / 2 - 166);
            break;
        }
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
        drawCentered(TextFormat("Fichiers corrompus recuperes : %d / %d", bonusFoundCount(), bonusLevelCount()), h / 2 - 22, 18, kBonusColor);
        menu.draw(h / 2 + 8);
        break;
    }
    default:
        break;
    }
}

int Game::panelRows() const
{
    int rows = bugsAvailable();
    for (int i = rows; i < (int)glitches.size(); ++i)
        if (isActive(glitches[i].get())) rows = i + 1;   // encore actif apres le debug F6 : reste coupable
    return std::min(rows, 16);
}

bool Game::panelRowOpen(int i) const
{
    if (i >= panelRows()) return false;
    bool isNew = i == levelInfo(level).bugs - 1 && newBugTime > 0.f && !debugAllBugs;
    return isNew || isActive(glitches[i].get());
}

int Game::panelHeight() const
{
    int rows = panelRows();
    if (rows <= 0) return 0;   // niveau 0 : aucun bug, pas de panneau
    float h = kPanelHeader;
    for (int i = 0; i < rows; ++i) h += kRowShort + (kRowLong - kRowShort) * rowOpen[i];
    if (rows < (int)glitches.size()) h += kLockedRow;
    if (rows >= 2) h += kGaugeH;   // avec un seul bug, la jauge ne bouge jamais
    if (aliveTime < kFooterTime) h += kFooterH;
    return (int)h + 6;
}

void Game::drawGlitchPanel()
{
    const int ph = panelHeight();
    if (ph <= 0) return;
    const int x = GetScreenWidth() - kPanelWidth - 10, y0 = 10;
    DrawRectangle(x, y0, kPanelWidth, ph, { 0, 0, 30, 170 });
    DrawRectangleLines(x, y0, kPanelWidth, ph, { 80, 140, 255, 200 });
    drawShadowed("BUGS DEBLOQUES", x + 12, y0 + 11, 20, SKYBLUE);

    const int rows = panelRows();
    const float t = (float)GetTime();
    const bool warn = heat >= kHeatWarning && !crashPhase;   // finale, phase 2 : la surchauffe est le but
    const bool flashes = settings().screenFlashes;   // clignotements coupes : alerte fixe
    const bool blink = warn && flashes && std::fmod(t, 0.4f) < 0.2f;
    int y = y0 + kPanelHeader;
    for (int i = 0; i < rows; ++i) {
        const Glitch* g = glitches[i].get();
        const float open = rowOpen[i];
        const int rh = (int)(kRowShort + (kRowLong - kRowShort) * open);
        const bool on = isActive(g);
        const Color bc = bugColor(i);
        Rectangle row = { (float)x + 4, (float)y - 3, (float)kPanelWidth - 8, (float)rh - 2 };
        if (on) DrawRectangleRec(row, ColorAlpha(bc, 0.3f));
        // Eclair quand on vient d'activer / couper ce bug
        float pulse = panelPulse[i];
        if (pulse > 0.f) {
            Color glow = g->instant() ? GOLD : on ? bc : Color{ 160, 200, 255, 255 };
            DrawRectangleRec(row, ColorAlpha(glow, 0.45f * pulse));
            DrawRectangleLinesEx(row, 2, ColorAlpha(glow, pulse));
        }
        // Surchauffe imminente : les bugs actifs clignotent en rouge (ceux qu'il faut couper)
        if (on && (blink || (warn && !flashes))) DrawRectangleLinesEx(row, 2, { 255, 60, 50, 255 });
        // Bug tout juste debloque : cadre dore qui clignote, NOUVEAU a la place de l'etat
        const bool isNew = i == levelInfo(level).bugs - 1 && newBugTime > 0.f && !debugAllBugs;
        const float nb = 0.5f + 0.5f * std::sin(t * 8.f);
        if (isNew) DrawRectangleLinesEx(row, 2, ColorAlpha(GOLD, 0.4f + 0.6f * nb));

        // Touche : carre a la couleur du bug, chiffre en noir
        DrawRectangle(x + 12, y, 22, 22, on ? bc : ColorBrightness(bc, -0.3f));
        const char* key = TextFormat("%d", i + 1);
        DrawText(key, x + 12 + (22 - MeasureText(key, 20)) / 2, y + 1, 20, BLACK);

        const char* tag = isNew ? "NOUVEAU" : g->instant() ? "INSTANT" : on ? "ON" : "OFF";
        Color tc = isNew ? ColorAlpha(GOLD, 0.5f + 0.5f * nb) : g->instant() ? GOLD : on ? bc : DARKGRAY;
        int tw = MeasureText(tag, 14);
        DrawText(tag, x + kPanelWidth - 12 - tw, y + 4, 14, tc);
        Color nc = on ? WHITE : Color{ 190, 190, 210, 255 };
        int nameX = x + 42, nameW = x + kPanelWidth - 12 - tw - 14 - nameX;
        drawFitted(g->name(), nameX, y + 2, 18, nameW, nc);
        // Description : seulement sur une ligne depliee (apparait une fois la ligne assez haute)
        if (open > 0.6f) {
            float a = (open - 0.6f) / 0.4f;
            drawFitted(g->description(), x + 12, y + 27, 14, kPanelWidth - 24,
                       ColorAlpha(on ? RAYWHITE : Color{ 170, 170, 190, 255 }, a));
        }
        y += rh;
    }
    if (rows < (int)glitches.size()) {
        int locked = (int)glitches.size() - rows;
        DrawText(TextFormat("+%d bug%s verrouille%s", locked, locked > 1 ? "s" : "", locked > 1 ? "s" : ""),
                 x + 12, y + 3, 16, { 100, 100, 125, 255 });
        y += kLockedRow;
    }
    // Jauge de surchauffe : verte, orange, puis rouge qui clignote avant la coupure
    if (rows >= 2) {
        int gy = y + 4;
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
        y += kGaugeH;
    }
    if (aliveTime < kFooterTime) {
        const char* keys = rows > 1 ? TextFormat("Touches 1-%d : activer / couper", rows) : "Touche 1 : activer / couper";
        DrawText(keys, x + 12, y + 4, 14, GRAY);
    }
}

void Game::drawBanner()
{
    if (bannerTime <= 0.f || bannerTitle.empty()) return;
    // Bandeau a gauche du panneau des bugs pour ne pas le recouvrir (toute la largeur sans panneau)
    int h = GetScreenHeight(), y = h / 4;
    int w = panelHeight() > 0 ? GetScreenWidth() - kPanelWidth - 20 : GetScreenWidth();
    // Entree : glisse depuis la gauche et ralentit en arrivant
    float in = std::clamp((bannerDuration - bannerTime) / kBannerSlide, 0.f, 1.f);
    float ease = 1.f - (1.f - in) * (1.f - in) * (1.f - in);
    int x = (int)(-(1.f - ease) * w);
    float a = std::min(1.f, bannerTime);
    const int extra = bannerNote.empty() ? 0 : kBannerNoteH;
    DrawRectangle(x, y - 10, w, 80 + extra, ColorAlpha(bannerColor, 0.7f * a));
    DrawRectangle(x, y - 10, w, 2, ColorAlpha(ColorBrightness(bannerColor, 0.5f), a));
    DrawRectangle(x, y + 68 + extra, w, 2, ColorAlpha(ColorBrightness(bannerColor, 0.5f), a));
    const char* title = bannerTitle.c_str();
    const char* text = bannerText.c_str();
    int ts = MeasureText(text, 20) > w - 20 ? 16 : 20;
    drawShadowed(title, x + (w - MeasureText(title, 30)) / 2, y - 1, 30, ColorAlpha(WHITE, a));
    drawShadowed(text, x + (w - MeasureText(text, ts)) / 2, y + 40 + (20 - ts) / 2, ts, ColorAlpha({ 255, 220, 120, 255 }, a));
    if (extra > 0) {
        const char* note = bannerNote.c_str();
        int ns = MeasureText(note, 18) > w - 20 ? 15 : 18;
        drawShadowed(note, x + (w - MeasureText(note, ns)) / 2, y + 68 + (18 - ns) / 2, ns, ColorAlpha({ 220, 225, 240, 255 }, a));
    }
}

void Game::drawOffscreenMarkers()
{
    if (introCam > 0.f) return;   // plan d'ensemble : la piece entiere est a l'ecran, les fleches 3D suffisent
    int w = GetScreenWidth(), h = GetScreenHeight();
    const int ph = panelHeight();
    const float margin = 56.f, panelBottom = 10.f + ph, panelLeft = w - kPanelWidth - 10.f;
    // Chrono, stabilite et etoiles en haut a gauche, et la ligne du fantome du record dessous (drawGhostHud)
    const float hudRight = 238.f, hudBottom = settings().showGhost && bestGhost(level) ? 134.f : 110.f;
    const float low = hintBarShown() ? 180.f : 120.f;   // barre du bas, et celle de l'indice au-dessus
    Vector2 center = { w * 0.5f, h * 0.5f };
    Vector3 fwd = { camera.target.x - camera.position.x, camera.target.y - camera.position.y,
                    camera.target.z - camera.position.z };
    // Droite de l'ecran dans le monde (marche aussi camera retournee)
    const Vector3 up = camera.up;
    const Vector3 right = { fwd.y * up.z - fwd.z * up.y, fwd.z * up.x - fwd.x * up.z, fwd.x * up.y - fwd.y * up.x };
    // Le lutin a l'ecran : une pastille ne se pose jamais sur lui
    const Vector2 elf = GetWorldToScreen(toV(world.player.pos), camera);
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
        bool onScreen = !behind && s.x > margin && s.x < w - margin && s.y > margin && s.y < h - low + 10.f;
        if (onScreen) continue;   // visible : la fleche 3D suffit
        Vector2 v = { s.x - center.x, s.y - center.y };
        // Derriere la camera : sur le bord gauche ou droit, du cote ou il faut tourner (pas en bas, sur le lutin)
        if (behind) v = { rel.x * right.x + rel.y * right.y + rel.z * right.z >= 0.f ? 1.f : -1.f, 0.15f };
        if (v.x == 0.f && v.y == 0.f) v = { 0.f, 1.f };
        // Ramene sur le bord de l'ecran (en evitant le panneau des bugs et la barre du bas)
        float rightEdge = w - margin, top = margin, bottom = h - low, left = margin;
        float k = 1e9f;
        if (v.x > 0) k = std::min(k, (rightEdge - center.x) / v.x);
        if (v.x < 0) k = std::min(k, (left - center.x) / v.x);
        if (v.y > 0) k = std::min(k, (bottom - center.y) / v.y);
        if (v.y < 0) k = std::min(k, (top - center.y) / v.y);
        Vector2 p = { center.x + v.x * k, center.y + v.y * k };

        float len = std::sqrt(v.x * v.x + v.y * v.y);
        Vector2 d = { v.x / len, v.y / len }, n = { -d.y, d.x };
        Color c = e->kind == Kind::Gift ? kGiftColor : kChimneyColor;
        float pulse = e == nearest ? 1.f + 0.12f * std::sin(t * 6.f) : 0.85f;
        float r = 22.f * pulse;
        // Pastille (pointe et distance comprises, ~r + 26 px) hors du panneau des bugs :
        // sur le bord droit, elle descend sous le panneau ; en haut, elle passe a sa gauche
        const float reach = 22.f * 1.12f + 26.f;
        if (ph > 0 && p.y - reach < panelBottom && p.x + reach > panelLeft) {
            if (p.x >= rightEdge - 1.f && panelBottom + reach <= bottom) p.y = panelBottom + reach;
            else p.x = panelLeft - reach;
        }
        // Ni sur le chrono et les etoiles : sur le bord gauche, elle descend dessous ; en haut, elle passe a droite
        if (p.y - reach < hudBottom && p.x - reach < hudRight) {
            if (p.x <= left + 1.f) p.y = hudBottom + reach;
            else p.x = hudRight + reach;
        }
        // Pas sur le lutin (rectangle de 180 x 200 px autour de lui)
        if (std::fabs(p.x - elf.x) < 90.f + reach && std::fabs(p.y - elf.y) < 100.f + reach)
            p.x = elf.x + (p.x < elf.x ? -1.f : 1.f) * (90.f + reach);
        // Pastille + pointe vers la cible
        Vector2 tip = { p.x + d.x * (r + 20.f), p.y + d.y * (r + 20.f) };
        Vector2 b1 = { p.x + d.x * (r - 4.f) + n.x * 15.f, p.y + d.y * (r - 4.f) + n.y * 15.f };
        Vector2 b2 = { p.x + d.x * (r - 4.f) - n.x * 15.f, p.y + d.y * (r - 4.f) - n.y * 15.f };
        DrawCircleV(p, r + 3.f, { 0, 0, 0, 150 });
        DrawTriangle(tip, b2, b1, c);
        DrawTriangle(tip, b1, b2, c);
        DrawCircleV(p, r, ColorAlpha(c, 0.9f));
        DrawCircleV(p, r - 4.f, { 20, 20, 40, 230 });
        drawObjectiveIcon(p, e->kind == Kind::Gift, c);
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
    // Fond sous le chrono et la stabilite du HUD (Tache 3), dans le prolongement de celui des etoiles :
    // lisibles sur un sprite clair (bois, neige, renne tout pres de la camera)
    if (state == GameState::Playing && completeDelay <= 0.f) drawNpcTalk();   // bulles des lutins PNJ, sous le HUD
    DrawRectangle(6, 6, 232, 52, { 0, 0, 0, 110 });
    drawHUD(world);
    drawRunHud();   // etoiles en direct, R maintenu (lot progression)
    santaCallDraw();   // le Pere Noel sur l'ecran geant (en jeu et sous le menu pause)
    if (state == GameState::Playing) {
        drawOffscreenMarkers();
        drawHeatGauge();
    }
    int h = GetScreenHeight(), w = GetScreenWidth();
    // Bas d'ecran : degrade (l'ombre du lutin n'est plus coupee net), objectif avec son icone
    const bool carry = world.carryingGift;
    const char* goal = crashPhase ? "Allume plusieurs bugs a la fois : fais planter le serveur !"
                     : carry ? "Livre le cadeau dans une cheminee (fleche rouge)" : "Ramasse un cadeau (fleche jaune)";
    const Color gc = crashPhase ? SKYBLUE : carry ? Color{ 255, 120, 100, 255 } : kGiftColor;
    DrawRectangleGradientV(0, h - 90, w, 90, { 0, 0, 0, 0 }, { 0, 0, 0, 170 });
    if (completeDelay <= 0.f) {   // crash de fin de niveau : tout est livre, plus d'objectif
        const int iw = crashPhase ? 0 : 32;   // finale, phase 2 : ni cadeau ni cheminee, pas d'icone
        int gw = MeasureText(goal, 20), gx = (w - gw - iw) / 2;
        if (iw > 0) drawObjectiveIcon({ gx + 11.f, h - 54.f }, !carry, carry ? kChimneyColor : kGiftColor);
        drawShadowed(goal, gx + iw, h - 63, 20, gc);
    }
    drawCentered(TextFormat("%s  -  Cheminees : %d / %d%s", levelLabel(level), chimneysDelivered(world), chimneyCount(world),
                            aliveTime < 20.f ? "  -  Echap : pause" : ""),
                 h - 30, 16, { 230, 230, 240, 255 });
    if (canPickup(world)) drawCentered("[E] Ramasser", h - 120, 30, RAYWHITE);
    if (canDeliver(world)) drawCentered("[E] Livrer", h - 120, 30, RAYWHITE);
    // Indice apres un long moment sans livraison (masque quand une action E est proposee)
    if (hintBarShown()) {
        const char* hint = currentHint();
        unsigned char a = (unsigned char)(255 * std::min(1.f, (stuckTime - hintDelay(level)) / 1.5f));   // fondu
        int size = MeasureText(hint, 20) < GetScreenWidth() - 40 ? 20 : 16;
        DrawRectangle(0, h - 128, GetScreenWidth(), 54, { 0, 0, 0, (unsigned char)(a * 0.55f) });
        drawCentered("INDICE", h - 124, 16, { 255, 200, 0, a });
        drawCentered(hint, h - 104, size, { 255, 255, 255, a });
    }
    drawGlitchPanel();
    // Pas pendant le crash de fin de niveau : bannerTime y est fige (bandeau d'intro a moitie entre apres
    // un F5 du mode jury, bandeau de la phase 2 quand le serveur de la finale plante)
    if (banner && completeDelay <= 0.f) drawBanner();
}

// Bulles des lutins PNJ (npc.cpp), estompees sur le HUD central : bandeau, message, bas d'ecran, panneau
void Game::drawNpcTalk()
{
    const float w = (float)GetScreenWidth(), h = (float)GetScreenHeight();
    std::vector<Rectangle> avoid = { { 0.f, h - 130.f, w, 130.f } };
    if (bannerTime > 0.f) avoid.push_back({ 0.f, h / 4.f - 10.f, w, 80.f + (bannerNote.empty() ? 0.f : (float)kBannerNoteH) });
    if (toastTime > 0.f) avoid.push_back({ playCenterX() - 260.f, h * 0.26f - 30.f, 520.f, h / 4.f + 130.f - h * 0.26f });
    if (panelHeight() > 0) avoid.push_back({ w - kPanelWidth - 10.f, 0.f, kPanelWidth + 10.f, (float)panelHeight() + 20.f });
    drawNpcBubbles(world, camera, avoid);
}

void Game::drawHeatGauge()
{
    if (heat <= 0.01f || completeDelay > 0.f) return;
    // Au-dessus de la tete (dans le sens de la gravite : la camera retournee la garde en haut de l'ecran)
    const Entity& p = world.player;
    Vec3 pos = interpolated(prevPlayerPos, p.pos);
    float up = world.gravity >= 0 ? 1.f : -1.f;
    Vector2 s = GetWorldToScreen({ pos.x, pos.y + up * (p.size.y / 2 + 0.1f), pos.z }, camera);
    s.x = std::clamp(s.x, 90.f, GetScreenWidth() - 90.f);
    s.y = std::clamp(s.y, 60.f, GetScreenHeight() - 150.f);

    const int n = (int)active.size();
    const bool heating = n >= 2, warn = heat >= kHeatWarning && !crashPhase;
    const float t = (float)GetTime();
    const bool flashes = settings().screenFlashes;   // clignotements coupes : barre et texte rouges fixes
    const bool blink = warn && flashes && std::fmod(t, 0.4f) < 0.2f;
    Color gc = !heating ? Color{ 90, 170, 255, 255 }   // un bug ou moins : la charge redescend
             : heat < 0.5f ? Color{ 80, 200, 110, 255 } : warn ? Color{ 255, 60, 50, 255 } : Color{ 255, 170, 40, 255 };
    const int bw = 120, bh = 10;
    int bx = (int)s.x - bw / 2, by = (int)s.y - bh / 2;
    DrawRectangle(bx - 2, by - 2, bw + 4, bh + 4, { 20, 20, 30, 200 });
    DrawRectangle(bx, by, (int)(bw * heat), bh, gc);
    if (blink) DrawRectangleLinesEx({ (float)bx - 3, (float)by - 3, (float)bw + 6, (float)bh + 6 }, 2, WHITE);

    const char* label;
    int size = 16;
    Color lc = gc;
    float shakeX = 0.f;
    if (crashPhase) {
        // Finale, phase 2 : la surchauffe fait gagner, la jauge encourage au lieu d'alerter
        float rate = (n - 1) * kHeatPerExtraBug * kCrashPhaseHeat;
        label = heating ? TextFormat("PLANTAGE DANS %.1f s", (1.f - heat) / rate) : "ALLUME 2 BUGS OU PLUS";
        size = 18;
        lc = SKYBLUE;
    } else if (heating) {
        float secs = (1.f - heat) / ((n - 1) * kHeatPerExtraBug);   // avant la coupure, a ce rythme
        if (warn) {
            label = TextFormat("COUPE UN BUG !  %.1f s", secs);
            size = 20;
            lc = blink ? WHITE : Color{ 255, 70, 60, 255 };
            if (flashes) shakeX = std::sin(t * 60.f) * 2.f;
        } else {
            label = TextFormat("SURCHAUFFE DANS %.1f s", secs);
        }
    } else {
        label = "refroidit";
        size = 14;
        lc = { 150, 200, 255, 220 };
    }
    drawShadowed(label, (int)(s.x - MeasureText(label, size) / 2.f + shakeX), by - size - 6, size, lc);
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
    drawGhostHud(x, y + 50);   // fantome du record, s'il y en a un
    drawBonusHud(level);        // fichier corrompu : discret, en bas a gauche

    // R maintenu : barre qui se remplit avant de recommencer
    if (restartHold > 0.f) {
        const int cx = playCenterX(), by = GetScreenHeight() / 2 + 40, bw = 320;   // niveau 0 (sans panneau) : centre
        const char* txt = "Maintiens R : recommencer";
        DrawRectangle(cx - bw / 2 - 14, by - 36, bw + 28, 66, { 0, 0, 0, 170 });
        DrawText(txt, cx - MeasureText(txt, 20) / 2, by - 26, 20, RAYWHITE);
        DrawRectangle(cx - bw / 2, by + 6, bw, 10, { 60, 60, 80, 255 });
        DrawRectangle(cx - bw / 2, by + 6, (int)(bw * std::min(1.f, restartHold / kRestartHold)), 10, kChimneyColor);
    }
}

bool Game::hintBarShown() const
{
    return state == GameState::Playing && currentHint() && !canPickup(world) && !canDeliver(world);
}

const char* Game::currentHint(bool force) const
{
    if (!force && stuckTime < hintDelay(level)) return nullptr;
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
        drawVignette({ 10, 20, 60, 170 }, h / 5);
    }
    // Surchauffe : les bords rougissent a partir de 50 %, et battent une fois dans le rouge
    float hot = playing && completeDelay <= 0.f ? std::clamp((heat - 0.5f) / 0.5f, 0.f, 1.f) : 0.f;
    if (hot > 0.f) {
        float beat = heat >= kHeatWarning && settings().screenFlashes ? 0.8f + 0.2f * std::sin((float)GetTime() * 9.f) : 1.f;
        drawVignette({ 200, 20, 20, (unsigned char)(150.f * hot * beat) }, h / 4);
    }
    float crash = playing && completeDelay > 0.f ? 1.f - completeDelay / kCompleteDelay : 0.f;   // 0 -> 1
    bool flashes = settings().screenFlashes;   // desactivables (photosensibilite)
    // Fin de niveau : l'ecran bleu monte par-dessus le crash
    if (crash > 0.5f) DrawRectangle(0, 0, w, h, ColorAlpha({ 0, 0, 120, 255 }, (crash - 0.5f) * 2.f));
    if (flash > 0.f && flashes) DrawRectangle(0, 0, w, h, ColorAlpha(flashColor, std::min(0.6f, flash)));
    // Chrono sous tension
    if (playing && completeDelay <= 0.f && world.timeLeft < kTensionTime) {
        float t = (float)GetTime();
        // Meme arrondi que le chrono du HUD (%.0f) : les deux nombres a l'ecran restent egaux
        float beat = std::fmod(world.timeLeft + 0.5f, 1.f);   // 1 -> 0 entre deux changements du nombre
        int size = (int)(64 + 30 * beat * beat);
        const char* txt = TextFormat("%.0f", world.timeLeft);
        int x = playCenterX() - MeasureText(txt, size) / 2 + (int)(std::sin(t * 50.f) * 2.f);
        int y = juryMode ? 36 : 24;   // sous le badge du mode jury (en haut au centre)
        DrawText(txt, x + 4, y + 4, size, { 0, 0, 0, 140 });
        DrawText(txt, x, y, size, { 255, (unsigned char)(60 + 120 * (1.f - beat)), 50, 255 });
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
            int x = playCenterX() - (64 + MeasureText("REWIND", sz)) / 2;   // centre de la zone de jeu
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
        int x = playCenterX() - MeasureText(txt, size) / 2;
        DrawText(txt, x + 3, y + 3, size, { 0, 0, 0, (unsigned char)(a / 2) });
        DrawText(txt, x, y, size, { 255, 220, 90, a });
    }
    // Bug active / coupe : message central dans un cadre a sa couleur (grossit puis s'efface).
    // Pas pendant le crash de fin de niveau : toastTime y est fige et les bugs sont deja coupes
    if (toastTime > 0.f && playing && completeDelay <= 0.f) {
        float age = kToastDuration - toastTime;
        float scale = age < 0.1f ? 1.3f - 3.f * age : 1.f;
        float a = std::min(1.f, toastTime / 0.3f);
        int size = (int)(30.f * scale);
        const char* txt = toastText.c_str();
        int tw = MeasureText(txt, size);
        float bw = tw + 40.f, bh = size + 18.f;
        int cx = playCenterX();
        // Sous le bandeau s'il est affiche (ou l'etait a l'apparition du message : pas de saut quand il
        // s'efface) ; REWIND (h * 0.16) et "Livre !" (h * 0.36) restent libres
        float cy = toastLow || bannerTime > 0.f ? h / 4.f + 100.f : h * 0.26f;
        Rectangle r = { cx - bw / 2.f, cy - bh / 2.f, bw, bh };
        DrawRectangleRounded(r, 0.35f, 8, { 0, 0, 0, (unsigned char)(150 * a) });
        DrawRectangleRounded(r, 0.35f, 8, ColorAlpha(toastColor, 0.35f * a));
        DrawRectangleRoundedLinesEx(r, 0.35f, 8, 2.f, ColorAlpha(toastColor, a));
        drawShadowed(txt, cx - tw / 2, (int)(cy - size / 2.f), size, ColorAlpha(WHITE, a));
    }
}

void Game::drawScene(const Camera3D& cam)
{
    ClearBackground({ 20, 24, 40, 255 });
    BeginMode3D(cam);
    drawLevel(world, cam);
    drawBonus(world, cam);   // fichier corrompu du niveau, s'il n'est pas encore ramasse
    if (state == GameState::Playing || state == GameState::Paused || state == GameState::Boss) drawPlayer(world, cam);
    if (state == GameState::Boss || (state == GameState::Paused && bossPaused)) bossDraw3D(world, cam);   // SANTA.EXE
    else if (levelInfo(level).finale
             && (state == GameState::Playing || state == GameState::Paused || state == GameState::LevelComplete
                 || state == GameState::Defeat)) {
        // Avant le combat : le Pere Noel dans l'ecran bleu, corrompu au fil des livraisons puis de la surchauffe
        int total = chimneyCount(world), done = chimneysDelivered(world);
        float c = crashPhase || completeDelay > 0.f ? 0.45f + 0.55f * heat : (total ? 0.45f * done / total : 0.f);
        if (state == GameState::LevelComplete) c = 1.f;
        bossScreenDraw(cam, c);
    }
    drawRecordGhost();   // course contre le record (en jeu et en pause)
    if (state == GameState::Playing) { drawMarkers(world, cam); drawGuide(world); }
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
    bool lerp = state == GameState::Playing || levelPaused();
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
    cam.position.y += camDip;          // plongeon a l'atterrissage
    cam.target.y += camDip * 0.7f;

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
        drawNpcTalk();   // bulles des lutins (astuces), sous le HUD du boss
        bossDraw(world);
        drawHUD(world);
        break;
    case GameState::Paused:
        if (bossPaused) {
            bossDraw(world);
            drawHUD(world);
        } else {
            drawPlayingHud(false);
        }
        drawMenuScreen();
        break;
    default: drawMenuScreen(); break;
    }
    if (settings().showFps) DrawFPS(10, GetScreenHeight() - 100);
    if (juryMode) {
        // Petit badge en haut au centre : libre en jeu (chrono et etoiles a gauche, panneau a droite) et dans les menus
        const char* t = "JURY   F5 : finir   F9 : couper";
        int tw = MeasureText(t, 16), bx = (GetScreenWidth() - tw - 12) / 2;
        DrawRectangle(bx, 6, tw + 12, 24, { 0, 0, 0, 150 });
        DrawRectangleLines(bx, 6, tw + 12, 24, { 255, 200, 0, 200 });
        DrawText(t, bx + 6, 10, 16, { 255, 200, 0, 230 });
    }
    if (transition) endScreenGlitch();
    transit.draw();   // fondu au noir et carte de titre : hors de l'effet, lisibles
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
    juryMode = c.jury;
    captureIntro = c.intro;   // plan d'ensemble (play), aussi a l'arrivee d'une transition (go=)
    if (c.level >= 0 && c.from >= 0) {
        // Niveau precedent : le lutin y court vers la camera, puis on passe au niveau demande (orientation de depart)
        play(std::min(c.from, levelCount() - 1));
        PlayerInput back;
        back.fwd = -1.f;
        back.camYaw = camYaw;
        for (int i = 0; i < 60; ++i) updatePlayer(world, kFixedStep, back);
    }
    if (c.level >= 0) {
        play(std::min(c.level, levelCount() - 1));
        if (!c.banner) bannerTime = 0.f;   // avant les bugs : leur message central se place comme sans bandeau
        for (int k : c.bugs) toggleGlitch((size_t)(k - 1));
        if (c.hasPos) { world.player.pos = c.pos; resetPlayerMotion(); savePrevPositions(); }
        if (c.yaw > -999.f) camYaw = c.yaw;
        if (c.pitch > -999.f) camPitch = c.pitch;
        camSnap = true;   // position, cap ou tangage imposes : camera reposee net a la prochaine image
        if (c.complete)
            for (Entity& e : world.entities) if (e.kind == Kind::Chimney) e.used = true;
        crashes = c.crashes;
        hintShown = c.hint;
        if (c.delivered)   // cheminees livrees : fin du niveau, ou phase 2 de la finale, au premier pas
            for (Entity& e : world.entities) if (e.kind == Kind::Chimney) e.used = true;
        // Menu par-dessus un niveau (pause) : camera placee d'abord, sinon elle n'a jamais ete mise a jour (image noire)
        if (c.menu)
            for (int i = 0; i < 120; ++i) updateCamera(1.f / 60.f, world.player.pos);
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
    if (c.go) captureTransition(c.go);
}

void Game::captureTransition(const std::string& go)
{
    // Comme le joueur : bouton du menu ouvert (menu=...), ou R maintenu en jeu
    if (go == "hold") transitionTo(Go::Restart);
    else if (!go.empty() && go[0] >= '0' && go[0] <= '9') handleMenu(ID_LEVEL_0 + std::min(std::atoi(go.c_str()), levelCount()));   // levelCount() : boss
    else if (go == "next") handleMenu(ID_NEXT_LEVEL);
    else if (go == "replay") handleMenu(ID_REPLAY);
    else if (go == "restart") handleMenu(ID_RESTART);
    else if (go == "main") handleMenu(ID_MAIN_MENU);
    else if (go == "continue") handleMenu(ID_CONTINUE);
    else if (go == "new") handleMenu(ID_NEW_GAME);
    else TraceLog(LOG_WARNING, "CAPTURE go=%s inconnu", go.c_str());
}
