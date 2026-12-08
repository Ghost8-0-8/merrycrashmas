#include "level/npc.hpp"
#include "utils/spritesheet.hpp"
#include "boss/santa.hpp"
#include "raylib.h"
#include "rlgl.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace {
// --- Reglages ---
constexpr float kTalkOn = 3.f;        // m : la bulle apparait en dessous
constexpr float kTalkOff = 3.8f;      // m : elle disparait au-dela (hysteresis)
constexpr float kFadeTime = 0.3f;     // s de fondu de la bulle
constexpr float kLineTime = 4.5f;     // s par replique, puis la suivante
constexpr float kLookRange = 9.f;     // m : en dessous, le PNJ se tourne vers le lutin
constexpr float kTurnSpeed = 5.f;     // 1/s
constexpr float kHopTime = 0.35f;     // s : petit saut quand il commence a parler
constexpr float kHopHeight = 0.18f;   // m (a 1 m de haut)
constexpr float kDirMargin = 0.25f;   // marge avant de changer de planche de direction
constexpr float kNearCamera = 0.8f;   // m : camera plus pres -> pas dessine
constexpr int kBubbleFont = 18, kNameFont = 14;
constexpr int kBubbleMaxWidth = 290;  // px de texte par ligne
// Bonnet : pixels rouges satures dans le haut de chaque frame (mesure sur les planches du lutin)
constexpr float kHatZone = 0.34f;     // part haute de la frame ou chercher le bonnet
constexpr float kHatHueLow = 344.f, kHatHueHigh = 7.f, kHatMinSat = 0.58f, kHatMinValue = 0.12f;
const float kHatHues[HAT_COUNT] = { -1.f, 215.f, 280.f, 45.f, 130.f };   // -1 : bonnet rouge d'origine
const Color kHatColors[HAT_COUNT] = {   // nom dans la bulle
    { 235, 80, 70, 255 }, { 100, 160, 255, 255 }, { 195, 120, 255, 255 }, { 240, 190, 60, 255 }, { 90, 205, 115, 255 },
};

// Planches du lutin, ligne du repos seulement (8 frames)
constexpr int kSheetCols = 8, kSheetRows = 4;
const SpriteAnim kIdleAnim = { 0, 8, 6.f, true };
enum Dir { DIR_FACE, DIR_BACK, DIR_LEFT, DIR_RIGHT, DIR_COUNT };
const char* const kSheetPaths[DIR_COUNT] = {
    "assets/lutin/lutin-face.png", "assets/lutin/lutin-back.png",
    "assets/lutin/lutin-left.png", "assets/lutin/lutin-right.png",
};
SpriteSheet sheets[HAT_COUNT][DIR_COUNT];   // textures a nous : liberees avec UnloadTexture
bool loaded = false;

// --- Repliques (sans accents : la police n'en a pas) ---
struct Talk { const char* name; std::vector<const char*> lines; };
const Talk kTalks[TALK_COUNT] = {
    { "Gaston", { "Premier jour ? Bienvenue au service colis !", "Le serveur du Pere Noel tousse depuis ce matin...",
                  "Entre dans l'atelier, les cadeaux sont pres de la porte.",
                  "Moi, j'ai livre trois cheminees l'an dernier. Un record." } },
    { "Pilou", { "Ce bonhomme de neige, c'est moi qui l'ai code.", "Il a un bug : il ne fond jamais. C'est une feature.",
                 "Si tu vois un renne en double, ne dis rien au chef.", "Brr... meme le serveur a besoin d'un pull." } },
    { "Bernard", { "Le plafond ? C'est juste un sol a l'envers.", "Appuie sur 1 et tu comprendras mon mal de mer.",
                   "Ca marchait sur ma machine, je te jure.", "Le mur est trop haut ? Passe par en haut, voyons." } },
    { "Mireille", { "Les murs en bois sont decoratifs depuis la mise a jour.", "La brique, par contre, ne rigole pas.",
                    "J'ai perdu mon stylo dans la reserve. Et ma pause.", "Fuite de memoire ? Moi aussi, j'oublie tout." } },
    { "Totor", { "Le renne a fait un copier-coller de lui-meme.", "Cinq rennes, zero foin. Le budget va exploser.",
                 "Un pont de rennes, c'est plus solide qu'il n'y parait.", "Ne me demande pas lequel est l'original." } },
    { "Lucette", { "Le gouffre ? Il y a un chemin. On ne le voit pas, c'est tout.",
                   "Les deux sucres d'orge marquent le debut du chemin.", "Sans textures, tout est plus beau. En fil de fer.",
                   "J'ai signale le bug. Ticket numero 404, introuvable." } },
    { "Edmond", { "Les cadeaux sont dans la cave. Ne me demande pas pourquoi.", "Saute, prends, rembobine. Comme une cassette.",
                  "J'ai deja vecu ce moment. Trois secondes plus tot.", "Ctrl+Z, mais pour les lutins." } },
    { "Zoe", { "Sors par l'ouest, tu reviens par l'est. Logique.", "Le monde est rond. Enfin, carre. Mais il boucle.",
               "Index hors limites ? Moi je dis voyage gratuit.", "Les sucres d'orge marquent la sortie secrete." } },
    { "Firmin", { "Le conduit fait 50 cm. Toi, un peu plus.", "Ici on est petits, mais bien dimensionnes.",
                  "Mise a l'echelle : 35 %. Comme ma prime de Noel.", "Rapetisse, et mefie-toi de l'aspirateur." } },
    { "Huguette", { "Les presses vont trop vite. Le stagiaire a regle le tempo.", "Fige tout avec 8, puis passe tranquille.",
                    "Interblocage : deux lutins qui attendent le meme cafe.", "Tout s'arrete ? Ce n'est pas la fin, c'est la pause." } },
    { "Paulette", { "Recette : on teste tout, deux bugs a la fois.", "Surveille la charge serveur, ca chauffe vite.",
                    "Ce n'est pas un bug, c'est une feature non documentee.",
                    "La reserve n'a pas de sol. Ni de porte. Ni d'excuse." } },
    { "Norbert", { "Regression : ce qui marchait hier ne marche plus.", "On a corrige un bug. Il en est revenu trois.",
                   "Le retour en arriere, c'est ta sortie de secours.", "Tombe vers le haut, tu reviendras par le bas." } },
    { "Odette", { "Montee en charge : trois bugs, et le serveur transpire.", "Le broyeur a bu trop de chocolat chaud.",
                  "La salle noire a un sol. Invisible, mais un sol.", "J'ai redemarre le serveur. Il a redemarre la machine a cafe." } },
    { "Raymond", { "Mise en production un 24 decembre. Quelle idee.", "Si ca casse, on dira que c'est la neige.",
                   "Pas de tests, pas de bugs. Logique imparable.", "Le pare-feu s'ouvre par derriere. Comme tout ici." } },
    { "Gertrude", { "Le serveur central... tu es sur de vouloir entrer ?", "Livre les trois cheminees, et apres... allume tout.",
                    "Faire planter le serveur ? Enfin une bonne idee.", "As-tu essaye de l'eteindre et de le rallumer ?" } },
    { "Kevin", { "Ecran bleu. C'est mon fond d'ecran prefere.", "Le Pere Noel est en reunion. Depuis trois jours.",
                 "Si tu lis ceci, le serveur respire encore.", "Erreur 0xNOEL : trop de cadeaux en memoire." } },
    { "Pere Noel", { "Ho ho ho ! Te voila, mon petit stagiaire !", "Cette nuit, le serveur central pilote toute ma tournee.",
                     "Il imite ma voix, mon rire... ca me donne des frissons.",
                     "Si un jour je deviens bizarre... fais tout planter, d'accord ?",
                     "Allez, file a l'atelier ! Les cadeaux t'attendent." } },
    { "Gertrude", { "Ramasse un patch bleu, puis fonce sur lui !", "Appuie sur 8 : il se fige, comme les presses.",
                    "Avec 1, marche au plafond : il ne vole pas si haut.", "Sans patch, ne le touche surtout pas !" } },
    { "Kevin", { "Il est sorti de mon fond d'ecran !", "Il est plus lent que toi. Fais-le courir.",
                 "Trois patchs, et il retourne a la corbeille.", "Il traverse les murs. Toi aussi, avec 2." } },
};

std::vector<Npc> list;

float wrapAngle(float a)
{
    while (a > PI) a -= 2.f * PI;
    while (a < -PI) a += 2.f * PI;
    return a;
}

// Le segment a -> b traverse-t-il un mur ou un sol visible ? (la bulle ne parle pas a travers un mur)
bool blocked(const World& w, Vector3 a, Vector3 b)
{
    for (const Entity& e : w.entities) {
        if (!e.solid || !e.visible || (e.kind != Kind::Floor && e.kind != Kind::Wall)) continue;
        float t0 = 0.f, t1 = 1.f;
        const float o[3] = { a.x, a.y, a.z }, d[3] = { b.x - a.x, b.y - a.y, b.z - a.z };
        const float c[3] = { e.pos.x, e.pos.y, e.pos.z }, s[3] = { e.size.x, e.size.y, e.size.z };
        bool hit = true;
        for (int k = 0; k < 3 && hit; ++k) {
            float lo = c[k] - s[k] / 2 + 0.02f, hi = c[k] + s[k] / 2 - 0.02f;
            if (std::fabs(d[k]) < 1e-6f) { hit = o[k] > lo && o[k] < hi; continue; }
            float u0 = (lo - o[k]) / d[k], u1 = (hi - o[k]) / d[k];
            if (u0 > u1) std::swap(u0, u1);
            t0 = std::max(t0, u0);
            t1 = std::min(t1, u1);
            hit = t0 < t1;
        }
        if (hit) return true;
    }
    return false;
}

Vector3 headOf(const Npc& n) { return { n.feet.x, n.feet.y + n.height * 0.85f, n.feet.z }; }

// Copie de la ligne du repos d'une planche, bonnet recolore (hue < 0 : couleur d'origine)
SpriteSheet idleVariant(const SpriteSheet& base, float hue)
{
    SpriteSheet s;
    s.ok = base.ok;
    s.cols = base.cols;
    s.rows = 1;
    if (base.texture.id == 0 || (int)base.frames.size() < base.cols) return s;
    float bottom = 0.f;
    for (int i = 0; i < base.cols; ++i) {
        s.frames.push_back(base.frames[i]);
        s.refHeights.push_back(base.refHeights[i]);
        bottom = std::max(bottom, base.frames[i].y + base.frames[i].height);
    }
    Image full = LoadImageFromTexture(base.texture);
    ImageFormat(&full, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    int h = std::min(full.height, (int)bottom + 16);   // marge de l'atlas sous la ligne
    Image img = ImageFromImage(full, { 0.f, 0.f, (float)full.width, (float)h });
    UnloadImage(full);
    if (hue >= 0.f) {
        Color* px = (Color*)img.data;
        for (const Rectangle& f : s.frames) {
            int x0 = (int)f.x, x1 = std::min(img.width, (int)(f.x + f.width));
            int y0 = (int)f.y, y1 = std::min(img.height, (int)(f.y + f.height * kHatZone));
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) {
                    Color& c = px[y * img.width + x];
                    if (c.a < 10) continue;
                    Vector3 hsv = ColorToHSV(c);
                    bool red = hsv.x >= kHatHueLow || hsv.x <= kHatHueHigh;
                    if (!red || hsv.y < kHatMinSat || hsv.z < kHatMinValue) continue;
                    Color n = ColorFromHSV(hue, hsv.y, hsv.z);
                    c = { n.r, n.g, n.b, c.a };
                }
        }
    }
    s.texture = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&s.texture);
    SetTextureFilter(s.texture, TEXTURE_FILTER_TRILINEAR);
    return s;
}

// Decoupe le texte en lignes de kBubbleMaxWidth px au plus
std::vector<std::string> wrap(const char* text)
{
    std::vector<std::string> out;
    std::string line, word;
    auto flush = [&]() {
        if (word.empty()) return;
        std::string next = line.empty() ? word : line + " " + word;
        if (!line.empty() && MeasureText(next.c_str(), kBubbleFont) > kBubbleMaxWidth) {
            out.push_back(line);
            line = word;
        } else {
            line = next;
        }
        word.clear();
    };
    for (const char* p = text; *p; ++p) {
        if (*p == ' ') flush();
        else word += *p;
    }
    flush();
    if (!line.empty()) out.push_back(line);
    return out;
}
}

void clearNpcs() { list.clear(); }

void addNpc(Vec3 feet, NpcTalk talk, NpcHat hat, float height)
{
    Npc n{};
    n.feet = feet;
    n.talk = talk;
    n.hat = hat;
    n.height = height;
    n.clock = 0.37f * (float)list.size();   // pas tous synchrones
    list.push_back(n);
}

void addSanta(Vec3 feet, NpcTalk talk, float height)
{
    addNpc(feet, talk, HAT_RED, height);
    list.back().santa = true;
}

const std::vector<Npc>& npcs() { return list; }

void setNpcTalk(NpcTalk from, NpcTalk to)
{
    for (Npc& n : list)
        if (n.talk == from) {
            n.talk = to;
            n.line = -1;   // repart a la premiere replique
            n.lineTime = 0.f;
        }
}

void loadNpcs()
{
    for (int d = 0; d < DIR_COUNT; ++d) {
        SpriteSheet base = loadSpriteSheet(kSheetPaths[d], kSheetCols, kSheetRows);
        for (int h = 0; h < HAT_COUNT; ++h) sheets[h][d] = idleVariant(base, kHatHues[h]);
        unloadSpriteSheet(base);
    }
    loadSanta();
    loaded = true;
}

void unloadNpcs()
{
    if (!loaded) return;
    for (auto& row : sheets)
        for (SpriteSheet& s : row) {
            if (s.texture.id != 0) UnloadTexture(s.texture);   // pas unloadSpriteSheet : compteur du shader
            s = SpriteSheet{};
        }
    unloadSanta();
    loaded = false;
}

void updateNpcs(const World& w, float dt)
{
    const Vec3& p = w.player.pos;
    for (Npc& n : list) {
        float dx = p.x - n.feet.x, dz = p.z - n.feet.z, dy = p.y - (n.feet.y + n.height / 2);
        float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!w.frozen) {   // THREAD_DEADLOCK : animation et regard figes
            n.clock += dt;
            n.hop = std::max(0.f, n.hop - dt);
            if (d < kLookRange && dx * dx + dz * dz > 0.01f) {
                float target = std::atan2(dx, dz);
                n.facing = wrapAngle(n.facing + wrapAngle(target - n.facing) * (1.f - std::exp(-kTurnSpeed * dt)));
            }
        }
        bool near = d < (n.talking ? kTalkOff : kTalkOn)
                 && !blocked(w, { p.x, p.y + w.player.size.y * 0.3f, p.z }, headOf(n));
        if (near && !n.talking) {
            n.talking = true;
            if (n.bubble <= 0.01f) {   // nouvelle visite : replique suivante
                n.line = (n.line + 1) % (int)kTalks[n.talk].lines.size();
                n.lineTime = 0.f;
                if (!w.frozen) n.hop = kHopTime;
            }
        } else if (!near) {
            n.talking = false;
        }
        n.bubble = std::clamp(n.bubble + (n.talking ? dt : -dt) / kFadeTime, 0.f, 1.f);
        if (n.talking) {
            n.lineTime += dt;
            if (n.lineTime > kLineTime) {
                n.line = (n.line + 1) % (int)kTalks[n.talk].lines.size();
                n.lineTime = 0.f;
            }
        }
    }
}

void drawNpcs(const World& w, const Camera3D& cam, bool (*hidden)(Vector3))
{
    if (list.empty()) return;
    Vector3 f = { cam.target.x - cam.position.x, cam.target.y - cam.position.y, cam.target.z - cam.position.z };
    Vector3 r = { f.y * cam.up.z - f.z * cam.up.y, f.z * cam.up.x - f.x * cam.up.z, f.x * cam.up.y - f.y * cam.up.x };
    if (w.texturesVisible) {   // ombres au sol
        rlDrawRenderBatchActive();
        rlDisableDepthMask();
        for (const Npc& n : list) {
            if (hidden && hidden({ n.feet.x, n.feet.y, n.feet.z })) continue;
            float rad = 0.28f * n.height;
            DrawCylinder({ n.feet.x, n.feet.y + 0.012f, n.feet.z }, rad, rad, 0.004f, 16, { 0, 0, 0, 100 });
        }
        rlDrawRenderBatchActive();
        rlEnableDepthMask();
    }
    for (Npc& n : list) {
        Vector3 feet = { n.feet.x, n.feet.y, n.feet.z };
        if (hidden && hidden(feet)) continue;   // vue en coupe : pas de PNJ devant une face masquee
        if (!w.texturesVisible) {
            // TEXTURE_NOT_FOUND : boite en fil de fer, comme le reste
            DrawCubeWires({ feet.x, feet.y + n.height / 2, feet.z }, 0.45f * n.height, n.height, 0.45f * n.height,
                          { 120, 255, 170, 255 });
            continue;
        }
        float cx = cam.position.x - feet.x, cy = cam.position.y - (feet.y + n.height / 2), cz = cam.position.z - feet.z;
        if (cx * cx + cy * cy + cz * cz < kNearCamera * kNearCamera) continue;
        // Planche selon la direction du regard vue de la camera (comme le lutin du joueur)
        float dx = std::sin(n.facing), dz = std::cos(n.facing);
        float away = dx * f.x + dz * f.z, toRight = dx * r.x + dz * r.z;
        float m = std::sqrt(away * away + toRight * toRight);
        if (m > 0) { away /= m; toRight /= m; }
        auto score = [&](int d) {
            return d == DIR_BACK ? away : d == DIR_FACE ? -away : d == DIR_RIGHT ? toRight : -toRight;
        };
        int dir = std::fabs(away) >= std::fabs(toRight) ? (away > 0 ? DIR_BACK : DIR_FACE)
                                                        : (toRight > 0 ? DIR_RIGHT : DIR_LEFT);
        if (dir != n.shownDir && score(dir) < score(n.shownDir) + kDirMargin) dir = n.shownDir;
        n.shownDir = dir;
        int col = spriteAnimFrame(kIdleAnim, n.clock);
        if (n.santa) {
            // Pere Noel : face (rit, salue), de dos, ou de profil en tendant un cadeau (planche tournee a droite)
            float hop = n.hop > 0.f ? std::sin(PI * (1.f - n.hop / kHopTime)) * kHopHeight * 0.6f * n.height : 0.f;
            Vector3 at = { feet.x, feet.y + hop, feet.z };
            if (dir == DIR_FACE) drawSanta(cam, SANTA_NORMAL, (int)(n.clock * 5.f) % 8, 0, at, n.height);
            else if (dir == DIR_BACK) drawSanta(cam, SANTA_NORMAL, 4 + (int)(n.clock * 3.f) % 4, 4, at, n.height);
            else drawSanta(cam, SANTA_NORMAL, (int)(n.clock * 3.f) % 3, 4, at, n.height, dir == DIR_LEFT);
            continue;
        }
        // Respiration, et petit saut quand il commence a parler
        float breathe = 1.f + 0.02f * std::sin(n.clock * 2.6f);
        float hop = n.hop > 0.f ? std::sin(PI * (1.f - n.hop / kHopTime)) * kHopHeight * n.height : 0.f;
        Vector3 at = { feet.x, feet.y + hop, feet.z };
        rlPushMatrix();
        rlTranslatef(at.x, at.y, at.z);
        rlScalef(1.f / std::sqrt(breathe), breathe, 1.f / std::sqrt(breathe));
        rlTranslatef(-at.x, -at.y, -at.z);
        drawSpriteBillboard(cam, sheets[n.hat][dir], col, 0, at, n.height);
        rlPopMatrix();
    }
}

void drawNpcBubbles(const World& w, const Camera3D& cam, const std::vector<Rectangle>& avoid)
{
    const int W = GetScreenWidth(), H = GetScreenHeight();
    Vector3 f = { cam.target.x - cam.position.x, cam.target.y - cam.position.y, cam.target.z - cam.position.z };
    for (const Npc& n : list) {
        if (n.bubble <= 0.f || n.line < 0) continue;
        Vector3 top = { n.feet.x, n.feet.y + n.height * 1.08f, n.feet.z };
        Vector3 v = { top.x - cam.position.x, top.y - cam.position.y, top.z - cam.position.z };
        if (v.x * f.x + v.y * f.y + v.z * f.z <= 0.f) continue;   // derriere la camera
        Vector2 s = GetWorldToScreen(top, cam);
        if (s.x < 0.f || s.x > W || s.y < 0.f || s.y > H) continue;   // PNJ hors ecran

        const Talk& t = kTalks[n.talk];
        std::vector<std::string> lines = wrap(t.lines[n.line]);
        int tw = MeasureText(t.name, kNameFont);
        for (const std::string& l : lines) tw = std::max(tw, MeasureText(l.c_str(), kBubbleFont));
        const int pad = 10, lineH = kBubbleFont + 4;
        float bw = (float)(tw + 2 * pad), bh = (float)(pad + kNameFont + 4 + lineH * (int)lines.size() + pad - 4);
        // Apparition : la bulle grossit un peu et monte (et a chaque nouvelle replique, un petit rebond)
        float a = n.bubble * n.bubble * (3.f - 2.f * n.bubble);
        float pop = n.lineTime < 0.15f ? 0.92f + 0.08f * (n.lineTime / 0.15f) : 1.f;
        float lift = (1.f - a) * 12.f;
        Rectangle r = { s.x - bw / 2.f, s.y - 14.f - bh + lift, bw, bh };
        r.x = std::clamp(r.x, 8.f, std::max(8.f, W - 8.f - bw));
        r.y = std::max(8.f, r.y);
        // Sur le HUD central (bandeau, message, barre du bas, panneau) : estompee
        for (const Rectangle& z : avoid)
            if (CheckCollisionRecs(r, z)) { a *= 0.3f; break; }
        if (a <= 0.01f) continue;
        Vector2 c = { r.x + r.width / 2.f, r.y + r.height / 2.f };
        Rectangle shown = { c.x - r.width * pop / 2.f, c.y - r.height * pop / 2.f, r.width * pop, r.height * pop };
        Color fill = { 250, 248, 240, (unsigned char)(235 * a) };
        Color edge = ColorAlpha(kHatColors[n.hat], a);
        // Pointe vers la tete du PNJ
        float tx = std::clamp(s.x, shown.x + 14.f, shown.x + shown.width - 14.f), ty = shown.y + shown.height;
        DrawTriangle({ tx - 8.f, ty - 1.f }, { s.x, std::max(ty + 1.f, s.y - 4.f) }, { tx + 8.f, ty - 1.f }, fill);
        DrawRectangleRounded(shown, 0.3f, 8, fill);
        DrawRectangleRoundedLinesEx(shown, 0.3f, 8, 2.f, edge);
        float x = shown.x + pad * pop, y = shown.y + pad * pop;
        DrawText(t.name, (int)x, (int)y, kNameFont, ColorAlpha(ColorBrightness(kHatColors[n.hat], -0.35f), a));
        y += kNameFont + 4;
        for (const std::string& l : lines) {
            DrawText(l.c_str(), (int)x, (int)y, kBubbleFont, ColorAlpha({ 30, 30, 40, 255 }, a));
            y += lineH;
        }
        (void)w;
    }
}
