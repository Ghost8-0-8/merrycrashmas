#include "boss/boss.hpp"
#include "boss/santa.hpp"
#include "glitches/screen_glitch.hpp"
#include "level/level.hpp"
#include "level/npc.hpp"
#include "ui/ui.hpp"
#include "raylib.h"
#include "rlgl.h"
#include <algorithm>
#include <cmath>
#include <vector>

// SANTA.EXE : apres le plantage du serveur (finale), il redemarre... avec la tete du Pere Noel.
// Intro (il parle), combat (poursuite, patchs), dissolution, puis le vrai Pere Noel se releve.
namespace {
// --- Reglages ---
constexpr float kSantaHeight = 1.9f;        // m : le vrai Pere Noel (le lutin fait 1,2 m)
constexpr float kExeHeight = 2.7f;          // m : SANTA.EXE, plus grand, c'est le boss
constexpr float kSpeed = 3.4f;              // m/s au depart (le lutin court a 6 m/s)
constexpr float kSpeedPerHit = 0.7f;        // il accelere a chaque patch encaisse
constexpr float kRiseSpeed = 2.5f;          // m/s : il levite vers la hauteur du lutin...
constexpr float kNearRadius = 3.f;          // m : pres du lutin, il descend a sa hauteur
constexpr float kMaxLift = 2.2f;            // ...mais pas plus haut que ca au-dessus du sol (plafond : on lui echappe)
constexpr float kCatchRadius = 1.f;         // m, horizontal
constexpr float kPickRadius = 1.f;          // m : ramassage d'un patch au contact
constexpr float kStunTime = 2.5f;           // s au tapis apres un patch
constexpr float kGraceTime = 1.5f;          // s d'invincibilite du lutin apres une capture
constexpr int kHitsToWin = 3;
constexpr float kLineTime = 2.6f;           // s par replique
constexpr float kDissolveTime = 4.f;        // s : il se dissout
constexpr float kOutroLineTime = 3.4f;

const Vector3 kSantaStart = { 9.f, 0.f, 5.f };   // devant l'ecran bleu de la finale, a cote de l'estrade
const Vector3 kPatchSpots[kHitsToWin] = { { -9.f, 0.f, 6.f }, { 6.f, 0.f, -5.f }, { -3.f, 0.f, -5.f } };

// Intro : replique, duree (s, le temps de la voix enregistree s'il y en a une), voix (-1 : aucune)
struct IntroLine { const char* text; float time; int voice; };
const IntroLine kIntroLines[] = {
    { "REDEMARRAGE TERMINE.", 2.8f, VOICE_REBOOT },
    { "H0, H0, H0. J0IE, J0IE, J0YEUX N0EL.", 4.3f, VOICE_MERRY_CORRUPT },
    { "JE SUIS LE PERE NOEL. LA TOURNEE EST A MOI.", 2.6f, -1 },
    { "TOUT... DOIT... PLANTER.", 2.6f, -1 },
};
const char* const kHitLines[kHitsToWin] = {
    "ERR0R : PATCH NON AUTORISE",
    "M3M0IRE C0RR0MPUE... H0... H0...",
    "N0N... JE SUIS... LE VRAI...",
};
const char* const kCaughtLine = "CADEAU REFUSE. RETOUR A L'EXPEDITEUR.";
const char* const kOutroLines[] = {
    "Ho... ho... ho ? Ou suis-je ?",
    "Le serveur avait copie ma voix, mon rire... et ma tournee.",
    "Merci, petit stagiaire. Tu l'as fait planter pour de bon !",
    "Noel est sauve. Cette annee, on livre a l'ancienne : en traineau !",
};
constexpr int kIntroCount = sizeof(kIntroLines) / sizeof(kIntroLines[0]);
int introLine = -1;   // replique de l'intro en cours (sa voix est partie)

// Replique de l'intro a l'instant t (kIntroCount : intro finie), et depuis quand elle est affichee
int introAt(float t, float* age = nullptr)
{
    for (int i = 0; i < kIntroCount; ++i) {
        if (t < kIntroLines[i].time) { if (age) *age = t; return i; }
        t -= kIntroLines[i].time;
    }
    return kIntroCount;
}
constexpr int kOutroCount = sizeof(kOutroLines) / sizeof(kOutroLines[0]);

enum class Phase { Intro, Fight, Dissolve, Outro, Done };

struct Patch { Vector3 pos; bool taken = false; };

Phase phase = Phase::Done;
float phaseTime = 0.f, bossClock = 0.f;
Vector3 santa{};
float facingX = -1.f;          // sens du dernier deplacement vu de la camera (profil retourne)
Vector3 lastMove{};
bool moving = false;
int hits = 0;
float stun = 0.f, grace = 0.f;
std::vector<Patch> patches;
const char* shout = nullptr;   // replique de combat
float shoutTime = 0.f;
Camera3D lastCam{};

float frand(int seed)
{
    unsigned h = (unsigned)seed * 2654435761u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    return (float)(h & 0xffff) / 65535.f;
}

// Dessus du bloc bas (estrade, caisse) sous ce point : il levite par-dessus au lieu de s'y enfoncer.
// Les murs qui montent au plafond (cage de verre, corniche) ne comptent pas : il les traverse.
float groundAt(const World& w, float x, float z)
{
    float g = 0.f;
    for (const Entity& e : w.entities) {
        if (!e.solid || (e.kind != Kind::Floor && e.kind != Kind::Wall)) continue;
        float top = e.pos.y + e.size.y / 2;
        if (top > 3.5f || top <= g) continue;
        if (std::fabs(x - e.pos.x) < e.size.x / 2 + 0.3f && std::fabs(z - e.pos.z) < e.size.z / 2 + 0.3f) g = top;
    }
    return g;
}

void say(const char* line)
{
    shout = line;
    shoutTime = kLineTime;
}

bool carrying(const World& w) { return w.carryingGift; }

// Corps du lutin et du Pere Noel qui se touchent (cylindres verticaux)
bool touching(const World& w, Vector3 feet, float radius, float height)
{
    const Entity& p = w.player;
    float dx = p.pos.x - feet.x, dz = p.pos.z - feet.z;
    if (dx * dx + dz * dz > radius * radius) return false;
    float pb = p.pos.y - p.size.y / 2, pt = p.pos.y + p.size.y / 2;
    return pt > feet.y && pb < feet.y + height;
}

void playerCaught(World& w)
{
    w.carryingGift = false;   // jamais le cas (le patch porte le blesse), mais pas de cadeau sur la pile
    respawnPlayer(w);
    santa = kSantaStart;      // il retourne devant son ecran : pas de capture en boucle au depart
    stun = 0.8f;
    grace = kGraceTime;
    playSfx(SFX_CRASH);
    playGlitchSfx(GLITCH_SFX_2);
    startScreenGlitch(0.45f);
    say(kCaughtLine);
}

void santaHit(World& w)
{
    w.carryingGift = false;
    ++hits;
    stun = kStunTime;
    playSfx(SFX_DELIVER);
    playGlitchSfx(GLITCH_SFX_1 + std::min(hits, 4), 0.85f);
    startScreenGlitch(0.35f + 0.15f * hits);
    if (hits >= kHitsToWin) {
        phase = Phase::Dissolve;
        phaseTime = 0.f;
        shout = nullptr;
        startScreenGlitch(1.2f);
        playGlitchSfx(GLITCH_SFX_5, 0.7f);
        TraceLog(LOG_INFO, "BOSS SANTA.EXE dissous");
        return;
    }
    say(kHitLines[hits - 1]);
    TraceLog(LOG_INFO, "BOSS patch %d/%d", hits, kHitsToWin);
}

void updateFight(World& w, float dt)
{
    const Entity& p = w.player;
    grace = std::max(0.f, grace - dt);
    // Patchs : ramasses au contact
    if (!carrying(w))
        for (Patch& pa : patches)
            if (!pa.taken && touching(w, pa.pos, kPickRadius, 1.2f)) {
                pa.taken = true;
                w.carryingGift = true;
                playSfx(SFX_PICKUP);
                break;
            }

    moving = false;
    if (stun > 0.f) {
        stun -= dt;
    } else if (!w.frozen) {
        // Poursuite en ligne droite : c'est un programme, il traverse les murs et levite
        float dx = p.pos.x - santa.x, dz = p.pos.z - santa.z;
        float d = std::sqrt(dx * dx + dz * dz);
        float step = (kSpeed + kSpeedPerHit * hits) * dt;
        if (d > 0.3f) {
            float k = std::min(step, d - 0.3f) / d;
            santa.x += dx * k;
            santa.z += dz * k;
            lastMove = { dx / d, 0.f, dz / d };
            moving = true;
        }
        // Loin du lutin, il passe par-dessus l'estrade ; pres de lui, il se met a sa hauteur (sinon il reste
        // perche au-dessus d'un lutin colle a l'estrade, et personne ne peut plus toucher personne)
        const bool near = d < kNearRadius;
        float ground = near ? 0.f : groundAt(w, santa.x, santa.z);
        float ty = std::clamp(p.pos.y - p.size.y / 2, ground, ground + kMaxLift);
        float dy = ty - santa.y;
        santa.y += std::clamp(dy, -kRiseSpeed * dt, kRiseSpeed * dt);
        if (santa.y < ground) santa.y = std::min(ground, santa.y + 4.f * kRiseSpeed * dt);   // monte vite sur l'estrade
        santa.y = std::max(santa.y, 0.f);
    }
    santa.x = std::clamp(santa.x, w.boundsMin.x + 0.6f, w.boundsMax.x - 0.6f);
    santa.z = std::clamp(santa.z, w.boundsMin.z + 0.6f, w.boundsMax.z - 0.6f);

    if (stun <= 0.f && touching(w, santa, kCatchRadius, kExeHeight)) {
        if (carrying(w)) santaHit(w);
        else if (grace <= 0.f) playerCaught(w);
    } else if (stun > 0.f && carrying(w) && touching(w, santa, kCatchRadius, kExeHeight * 0.5f)) {
        santaHit(w);   // au tapis, il encaisse aussi
    }
}

// Colonne de la planche corrompue : la corruption monte avec les patchs, l'image saute parfois plus loin
int corruptCol(int cols, float fps)
{
    int base = std::min(hits * 2, cols - 3);
    int span = 3;
    int col = base + (int)(bossClock * fps) % span;
    if (frand((int)(bossClock * 12.f)) > 0.94f) col = cols - 1;   // parasite
    return std::clamp(col, 0, cols - 1);
}

// SANTA.EXE a l'image : le sprite corrompu, plus ses parasites en 3D (copies rouge et cyan decalees,
// petits sauts de cote, scintillement, pixels morts qui flottent autour). amount : 0 calme -> 1 en morceaux
void drawExe(const Camera3D& cam, int col, int row, Vector3 feet, float h, bool flip, Color tint, float amount)
{
    const float t = bossClock;
    const int tick = (int)(t * 14.f);
    Vector3 f = { cam.target.x - cam.position.x, 0.f, cam.target.z - cam.position.z };
    float fl = std::sqrt(f.x * f.x + f.z * f.z);
    Vector3 right = fl > 0.f ? Vector3{ -f.z / fl, 0.f, f.x / fl } : Vector3{ 1.f, 0.f, 0.f };
    // Saut de cote de temps en temps (l'image "decroche")
    float jump = frand(tick * 7 + 3) > 0.9f - 0.1f * amount ? (frand(tick) - 0.5f) * 0.35f * (0.4f + amount) * h : 0.f;
    Vector3 at = { feet.x + right.x * jump, feet.y, feet.z + right.z * jump };
    // Scintillement : l'image baisse parfois d'un coup
    unsigned char a = frand(tick * 11 + 1) > 0.93f ? (unsigned char)(tint.a * 0.45f) : tint.a;
    drawSanta(cam, SANTA_CORRUPT, col, row, at, h, flip, { tint.r, tint.g, tint.b, a });
    // Couleurs separees, par-dessus en additif (debordent sur les bords)
    float d = (0.025f + 0.07f * amount * (0.5f + frand(tick * 5))) * h;
    unsigned char ca = (unsigned char)(70 + 90 * amount);
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ADDITIVE);
    drawSanta(cam, SANTA_CORRUPT, col, row, { at.x - right.x * d, at.y, at.z - right.z * d }, h, flip, { 255, 0, 70, ca });
    drawSanta(cam, SANTA_CORRUPT, col, row, { at.x + right.x * d, at.y + 0.01f * h, at.z + right.z * d }, h, flip,
              { 0, 210, 255, ca });
    EndBlendMode();
    rlEnableDepthMask();
    // Pixels morts qui flottent autour de lui
    static const Color kPix[] = { { 255, 0, 120, 255 }, { 0, 255, 220, 255 }, { 255, 255, 255, 255 }, { 140, 60, 255, 255 } };
    int n = 6 + (int)(14.f * amount);
    for (int i = 0; i < n; ++i) {
        int k = tick / 2 * 31 + i * 17;
        if (frand(k) < 0.45f) continue;
        float sx = (frand(k + 1) - 0.5f) * h * 0.75f, sy = frand(k + 2) * h * 0.95f;
        float sz = (0.03f + 0.06f * frand(k + 3)) * h;
        Vector3 p = { at.x + right.x * sx, at.y + sy, at.z + right.z * sx };
        DrawCube(p, sz * (1.f + 2.f * frand(k + 4)), sz, sz, kPix[i % 4]);
    }
}
}

void bossStart(World& w)
{
    loadSanta();   // deja charge avec les PNJ, sans effet sinon
    // Les cadeaux de la finale disparaissent : seuls les patchs comptent
    w.entities.erase(std::remove_if(w.entities.begin(), w.entities.end(),
                                    [](const Entity& e) { return e.kind == Kind::Gift; }),
                     w.entities.end());
    w.carryingGift = false;
    w.frozen = false;
    respawnPlayer(w);
    phase = Phase::Intro;
    phaseTime = bossClock = 0.f;
    santa = kSantaStart;
    lastMove = { -1.f, 0.f, 0.f };
    hits = 0;
    stun = grace = 0.f;
    shout = nullptr;
    patches.clear();
    for (const Vector3& s : kPatchSpots) patches.push_back({ s, false });
    playGlitchSfx(GLITCH_SFX_3, 0.6f);
    introLine = -1;
    setNpcTalk(TALK_FINALE, TALK_BOSS);           // les lutins de la salle donnent des astuces contre lui
    setNpcTalk(TALK_SCREEN, TALK_BOSS_SCREEN);
    startScreenGlitch(0.8f);
    TraceLog(LOG_INFO, "BOSS SANTA.EXE demarre");
}

void bossUpdate(World& w, float dt)
{
    bossClock += dt;
    phaseTime += dt;
    shoutTime = std::max(0.f, shoutTime - dt);
    switch (phase) {
    case Phase::Intro: {
        int i = introAt(phaseTime);
        if (i != introLine && i < kIntroCount) {   // nouvelle replique : sa voix enregistree
            introLine = i;
            if (kIntroLines[i].voice >= 0) playVoice(kIntroLines[i].voice);
        }
        if (i >= kIntroCount) {
            phase = Phase::Fight;
            phaseTime = 0.f;
            grace = 0.5f;
        }
        break;
    }
    case Phase::Fight: updateFight(w, dt); break;
    case Phase::Dissolve:
        if (phaseTime >= kDissolveTime) {
            phase = Phase::Outro;
            phaseTime = 0.f;
            playSfx(SFX_WIN);
        }
        break;
    case Phase::Outro:
        if (phaseTime >= kOutroCount * kOutroLineTime + 1.f) phase = Phase::Done;
        break;
    case Phase::Done: break;
    }
}

void bossDraw3D(const World& w, const Camera3D& cam)
{
    lastCam = cam;
    if (phase == Phase::Done && hits < kHitsToWin) return;   // pas demarre
    const float t = bossClock;

    // Patchs : cadeaux qui flottent et brillent
    if (phase == Phase::Fight)
        for (size_t i = 0; i < patches.size(); ++i) {
            if (patches[i].taken) continue;
            Vector3 b = patches[i].pos;
            b.y += 0.25f + 0.15f * std::sin(t * 3.f + (float)i);
            drawGlow(cam, { b.x, b.y + 0.35f, b.z }, 2.2f + 0.3f * std::sin(t * 5.f + (float)i), { 80, 200, 255, 200 });
            drawGift(cam, (int)i, b);
        }

    // Sens du regard vu de la camera : profils de la planche tournes vers la droite de l'ecran
    Vector3 f = { cam.target.x - cam.position.x, 0.f, cam.target.z - cam.position.z };
    Vector3 right = { -f.z, 0.f, f.x };   // droite de l'ecran dans le plan du sol
    float side = lastMove.x * right.x + lastMove.z * right.z;
    if (std::fabs(side) > 0.2f) facingX = side;
    bool flip = facingX < 0.f;

    // Ombre
    if (w.texturesVisible && phase != Phase::Outro && phase != Phase::Done)
        DrawCylinder({ santa.x, santa.y + 0.015f, santa.z }, 0.7f, 0.7f, 0.004f, 16, { 0, 0, 0, 120 });

    switch (phase) {
    case Phase::Intro: {
        int n = santaFrames(SANTA_CORRUPT, 0);
        int col = n ? (int)(t * 5.f) % std::max(1, n / 2) : 0;
        if (frand((int)(t * 10.f)) > 0.85f) col = n - 1;
        drawGlow(cam, { santa.x, santa.y + 1.f, santa.z }, 3.f, { 120, 40, 255, 120 });
        drawExe(cam, col, 0, santa, kExeHeight, false, WHITE, 0.45f);
        break;
    }
    case Phase::Fight: {
        Color tint = grace > 0.f && (int)(t * 12.f) % 2 ? Color{ 255, 255, 255, 140 } : WHITE;
        if (stun > 0.f) {   // au tapis
            int col = std::min(hits - 1, 1) + ((int)(t * 4.f) % 2);
            drawExe(cam, std::max(col, 0), 4, santa, kExeHeight, flip, WHITE, 0.7f);
        } else if (moving) {
            int row = hits >= 1 ? 2 : 1;   // marche, puis course quand il s'enerve
            drawExe(cam, corruptCol(santaFrames(SANTA_CORRUPT, row), 9.f), row, santa, kExeHeight, flip, tint,
                    0.3f + 0.2f * hits);
        } else {
            drawExe(cam, corruptCol(santaFrames(SANTA_CORRUPT, 0), 6.f), 0, santa, kExeHeight, false, tint,
                    0.3f + 0.2f * hits);
        }
        drawGlow(cam, { santa.x, santa.y + 1.f, santa.z }, 2.5f + hits * 0.5f, { 160, 40, 255, 90 });
        break;
    }
    case Phase::Dissolve: {
        // Bras leve qui part en pixels, puis il s'effondre et se dissout
        float k = phaseTime / kDissolveTime;
        if (k < 0.45f) {
            int n = santaFrames(SANTA_CORRUPT, 3);
            drawExe(cam, (int)(k / 0.45f * n), 3, santa, kExeHeight, flip, WHITE, 0.8f + 0.2f * k);
        } else {
            int n = santaFrames(SANTA_CORRUPT, 4);
            drawExe(cam, (int)((k - 0.45f) / 0.55f * n), 4, santa, kExeHeight, flip, WHITE, 1.f);
        }
        drawGlow(cam, { santa.x, santa.y + 0.8f, santa.z }, 4.f * (1.f - k) + 1.f, { 120, 160, 255, 160 });
        break;
    }
    case Phase::Outro:
    case Phase::Done: {
        // Le vrai Pere Noel : a terre, etoiles, se releve, salue, puis rit face au lutin
        Vector3 at = { santa.x, std::max(0.f, santa.y - phaseTime * 2.f), santa.z };   // il redescend au sol
        float k = phase == Phase::Done ? 99.f : phaseTime;
        if (k < 1.6f) drawSanta(cam, SANTA_NORMAL, k < 0.6f ? 0 : 1, 5, at, kSantaHeight);
        else if (k < 3.4f) drawSanta(cam, SANTA_NORMAL, 2 + (int)((k - 1.6f) / 0.6f), 5, at, kSantaHeight);
        else if (k < 5.f) drawSanta(cam, SANTA_NORMAL, 5, 5, at, kSantaHeight);
        else drawSanta(cam, SANTA_NORMAL, (int)(k * 5.f) % 8, 0, at, kSantaHeight);
        if (k < 1.6f) drawGlow(cam, { at.x, at.y + 0.9f, at.z }, 1.6f, { 255, 220, 120, 150 });
        break;
    }
    }
}

void bossDraw(const World& w)
{
    const int W = GetScreenWidth(), H = GetScreenHeight();
    // Barre de corruption : SANTA.EXE en haut au centre
    if (phase == Phase::Intro || phase == Phase::Fight || phase == Phase::Dissolve) {
        const int bw = 420, bh = 18, x = (W - bw) / 2, y = 54;
        const char* name = "SANTA.EXE";
        int nw = MeasureText(name, 26);
        int jx = frand((int)(bossClock * 15.f)) > 0.8f ? GetRandomValue(-4, 4) : 0;
        DrawText(name, (W - nw) / 2 + jx + 2, y - 32, 26, { 255, 0, 80, 160 });
        DrawText(name, (W - nw) / 2 - jx, y - 34, 26, RAYWHITE);
        DrawRectangle(x - 3, y - 3, bw + 6, bh + 6, { 0, 0, 0, 170 });
        float life = 1.f - (float)hits / kHitsToWin;
        if (phase == Phase::Dissolve) life = 0.f;
        DrawRectangle(x, y, (int)(bw * life), bh, { 170, 40, 255, 255 });
        for (int i = 1; i < kHitsToWin; ++i) DrawRectangle(x + bw * i / kHitsToWin - 1, y, 2, bh, BLACK);
        DrawRectangleLines(x - 3, y - 3, bw + 6, bh + 6, { 120, 160, 255, 255 });
        if (phase == Phase::Fight) {
            const char* hint = carrying(w) ? "Patch en main : touche SANTA.EXE !"
                                           : "Ramasse un patch (cadeau lumineux) sans te faire attraper";
            int hw = MeasureText(hint, 20);
            DrawText(hint, (W - hw) / 2 + 1, y + bh + 13, 20, BLACK);
            DrawText(hint, (W - hw) / 2, y + bh + 12, 20, carrying(w) ? Color{ 120, 230, 255, 255 } : RAYWHITE);
            const char* tip = "Tes bugs marchent aussi : 8 le fige, 1 pour fuir au plafond";
            int pw = MeasureText(tip, 16);
            DrawText(tip, (W - pw) / 2, y + bh + 38, 16, { 200, 200, 220, 200 });
        }
    }

    // Dialogue en bas de l'ecran
    const char* who = nullptr;
    const char* text = nullptr;
    float lineAge = 0.f;
    if (phase == Phase::Intro) {
        int i = std::min(introAt(phaseTime, &lineAge), kIntroCount - 1);
        who = "SANTA.EXE";
        text = kIntroLines[i].text;
    } else if (phase == Phase::Fight && shout && shoutTime > 0.f) {
        who = "SANTA.EXE";
        text = shout;
        lineAge = kLineTime - shoutTime;
    } else if (phase == Phase::Outro && phaseTime > 1.f) {
        float t = phaseTime - 1.f;
        int i = std::min((int)(t / kOutroLineTime), kOutroCount - 1);
        who = "Pere Noel";
        text = kOutroLines[i];
        lineAge = t - i * kOutroLineTime;
    }
    if (text) {
        bool glitchy = who[0] == 'S';
        int chars = (int)(lineAge * 40.f);   // texte qui s'ecrit
        const int fs = 24, pad = 16;
        int tw = std::max(MeasureText(text, fs), MeasureText(who, 18));
        Rectangle r = { (W - tw - 2.f * pad) / 2.f, H - 190.f, tw + 2.f * pad, 76.f };
        DrawRectangleRounded(r, 0.25f, 8, glitchy ? Color{ 10, 0, 30, 220 } : Color{ 250, 246, 236, 235 });
        DrawRectangleRoundedLinesEx(r, 0.25f, 8, 2.f, glitchy ? Color{ 170, 40, 255, 255 } : Color{ 220, 40, 50, 255 });
        DrawText(who, (int)r.x + pad, (int)r.y + 10, 18, glitchy ? Color{ 255, 60, 120, 255 } : Color{ 200, 30, 40, 255 });
        const char* shown = TextSubtext(text, 0, chars);
        int ox = glitchy && frand((int)(bossClock * 20.f)) > 0.85f ? GetRandomValue(-3, 3) : 0;
        DrawText(shown, (int)r.x + pad + ox, (int)r.y + 36, fs, glitchy ? Color{ 200, 220, 255, 255 } : Color{ 30, 30, 40, 255 });
    }
}

bool bossDone() { return phase == Phase::Done; }

BossState bossState()
{
    BossState s;
    s.fighting = phase == Phase::Fight;
    s.hits = hits;
    s.santa = santa;
    for (const Patch& p : patches)
        if (!p.taken) s.patches.push_back(p.pos);
    return s;
}

void bossScreenDraw(const Camera3D& cam, float c)
{
    if (cam.position.x > 13.f) return;   // camera derriere l'ecran
    const float t = (float)GetTime();
    const int tick = (int)(t * 12.f);
    // Face de l'ecran bleu de la finale (x = 13,7, image tournee vers -x), a droite du texte
    const Vector3 feet = { 13.64f, 1.f, 3.6f }, right = { 0.f, 0.f, 1.f };
    const float h = 6.8f;
    SantaSheet sheet = SANTA_NORMAL;
    int col = (int)(t * 4.f) % 8;
    if (c >= 0.45f || frand(tick * 3 + 7) > 1.f - c * 1.2f) {   // l'image bascule sur SANTA.EXE
        sheet = SANTA_CORRUPT;
        int base = std::clamp((int)(c * 6.f), 0, 4);
        col = base + (int)(t * 6.f) % 3;
    }
    // Image qui saute de cote par moments
    float dz = frand(tick * 5 + 1) > 1.f - 0.5f * c ? (frand(tick) - 0.5f) * 1.2f * c : 0.f;
    unsigned char a = (unsigned char)(225 - 40 * frand(tick * 9));
    drawSantaFixed(sheet, col, 0, { feet.x, feet.y, feet.z + dz }, h, right, { 255, 255, 255, a });
    if (c > 0.2f) {   // fantome decale, couleurs separees
        BeginBlendMode(BLEND_ADDITIVE);
        drawSantaFixed(sheet, col, 0, { feet.x - 0.01f, feet.y, feet.z + dz + 0.25f * c }, h, right,
                       { 255, 0, 80, (unsigned char)(110 * c) });
        EndBlendMode();
    }
}
