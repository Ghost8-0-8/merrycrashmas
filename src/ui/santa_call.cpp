#include "ui/santa_call.hpp"
#include "boss/santa.hpp"
#include "ui/ui.hpp"
#include "raylib.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {
// --- Reglages ---
constexpr float kCharsPerSecond = 42.f;
constexpr float kLineHold = 2.2f;          // s apres la fin de la frappe
constexpr float kOpenTime = 0.28f;         // allumage / extinction facon tube cathodique
constexpr int kPanelW = 520, kPanelH = 176;
constexpr int kTextFont = 20, kNameFont = 16;

// Repliques par niveau (sans accents : la police n'en a pas). '!' en tete : SANTA.EXE parle a sa place.
// '~' en tete : pareil, avec sa voix enregistree (merrychristmasCorro.ogg), la replique dure aussi longtemps.
const std::vector<std::vector<const char*>> kCalls = {
    // 0 Premier jour (a l'entree de l'atelier)
    { "Allo ? Ici le Pere Noel, depuis la salle des serveurs !", "Le serveur qui gere la tournee tousse depuis ce matin.",
      "Livre les cadeaux de l'atelier. Je compte sur toi, stagiaire !" },
    // 1 Gravite inversee
    { "Le serveur a perdu le nord : la gravite s'est inversee !", "Appuie sur 1... et ne regarde pas en bas. Ou en haut.",
      "Je me sens tout leger, moi aussi. C'est normal ?" },
    // 2 Clipping
    { "Fuite de memoire ! Les murs ne sont plus tres solides.", "Avec 2, tu passes au travers. Pratique, non ?",
      "Bizarre... mon reflet a cligne avant moi." },
    // 3 Rennes dupliques
    { "Mes rennes ! Le serveur les a copies-colles !", "Fais-en des ponts, des escaliers. Tornade n'y verra que du feu.",
      "Combien de Peres Noel y a-t-il, d'ailleurs ? Ho... pardon." },
    // 4 Textures perdues
    { "Ecran noir dans la reserve : les textures ont disparu.", "Le chemin est la, meme invisible. Fais-moi confiance.",
      "Je ne vois plus mes mains... c'est normal, ca ?" },
    // 5 Retour en arriere
    { "Desynchronisation ! Le temps fait des boucles ici.", "Appuie sur 5 pour revenir trois secondes en arriere.",
      "J'ai deja dit ca ? J'ai deja dit ca ?" },
    // 6 Monde qui boucle
    { "Hors limites : le monde boucle sur lui-meme.", "Sors par un mur, tu reviendras par celui d'en face.",
      "Moi aussi je tourne en rond... dans les cables." },
    // 7 Miniature
    { "Mise a l'echelle : le serveur rapetisse tout ce qu'il touche !", "Passe par les conduits, petit lutin. Encore plus petit.",
      "Mon bonnet... il pixelise. Ne fais pas attention." },
    // 8 Tout se fige
    { "Interblocage : les machines s'emballent !", "Avec 8, tout se fige. Profites-en pour passer.",
      "Le serveur me copie, petit. Ma voix, mon rire...", "!S'IL PREND MA PLACE... FAIS-LE PLANTER." },
    // 9-12 Mode histoire (bonus, apres le boss : le Pere Noel est sauve, il reste des bugs a nettoyer)
    { "Ho ho ho ! Le serveur a redemarre, grace a toi.", "Mais il reste des bugs dans les recoins. Plein de bugs.",
      "Combine-les : chaque cheminee en demande plusieurs." },
    { "Regression : on repare un truc, trois autres cassent.", "Gare a la surchauffe : un bug, ca va. Plusieurs, ca chauffe.",
      "!H0 H0... pardon. Le hoquet. Un reste de SANTA.EXE." },
    { "Montee en charge : le serveur transpire, et moi aussi.", "Tu es le meilleur stagiaire de l'annee. Vraiment.",
      "Encore un effort, et la tournee part a l'heure !" },
    { "Mise en production. Un 24 decembre. Quelle idee.", "C'est le dernier test. Apres, on part en traineau.",
      "Si ca casse, on dira que c'est la neige." },
    // 13 Finale
    { "~H0, H0, H0... J0IE, J0IE, J0YEUX N0EL !", "...Pardon. C'etait lui, pas moi. Tu es dans la salle du serveur central.",
      "Livre les trois cheminees, puis allume tout. Fais-le planter !",
      "!SANTA.EXE A PRIS LE CONTROLE. AU REVOIR, STAGIAIRE." },
};

bool active = false;
int level = 0;
float glitch = 0.f;        // 0 (propre) a 1 (finale)
float delay = 0.f;
int line = 0;
float lineTime = 0.f;
float openAnim = 0.f;      // 0 ferme -> 1 ouvert
bool closing = false;
float callClock = 0.f;

float hash01(int n)
{
    unsigned h = (unsigned)n * 2654435761u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    return (float)(h & 0xffff) / 65535.f;
}

const std::vector<const char*>& lines() { return kCalls[level]; }
bool voiced(int i) { return lines()[i][0] == '~'; }
bool evil(int i) { return lines()[i][0] == '!' || voiced(i); }
std::string text(int i) { return evil(i) ? std::string(lines()[i] + 1) : std::string(lines()[i]); }
float lineDuration(int i) { return voiced(i) ? 5.6f : (float)text(i).size() / kCharsPerSecond + kLineHold; }

void startLine()
{
    lineTime = 0.f;
    if (voiced(line)) playVoice(VOICE_MERRY_CORRUPT);
    else if (evil(line)) playGlitchSfx(GLITCH_SFX_2, 0.7f);
}

std::vector<std::string> wrap(const std::string& s, int width, int font)
{
    std::vector<std::string> out;
    std::string cur, word;
    auto flush = [&]() {
        if (word.empty()) return;
        std::string tryLine = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && MeasureText(tryLine.c_str(), font) > width) { out.push_back(cur); cur = word; }
        else cur = tryLine;
        word.clear();
    };
    for (char c : s) {
        if (c == ' ') flush();
        else word += c;
    }
    flush();
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// Texte parasite : quelques lettres remplacees, retirees au sort plusieurs fois par seconde
std::string corrupt(const std::string& s, float amount, int seed)
{
    static const char kJunk[] = "#%&@$/01<>";
    std::string out = s;
    for (size_t i = 0; i < out.size(); ++i)
        if (out[i] != ' ' && hash01(seed * 131 + (int)i * 7) < amount) out[i] = kJunk[(int)(hash01(seed + (int)i) * 9.99f)];
    return out;
}

// Portrait : image (normale ou corrompue), dechirures horizontales et couleurs separees
void drawPortrait(Rectangle r, bool bad, bool talking)
{
    const int tick = (int)(callClock * 14.f);
    SantaSheet sheet = SANTA_NORMAL;
    int col = talking ? (int)(callClock * 5.f) % 8 : 0;
    float g = glitch;
    if (bad) {
        sheet = SANTA_CORRUPT;
        col = 3 + (int)(callClock * 6.f) % 4;
        g = 1.f;
    } else if (g > 0.25f && hash01(tick * 3 + 1) > 1.f - 0.45f * g) {
        sheet = SANTA_CORRUPT;   // l'image saute sur la version corrompue un instant
        col = std::min(6, (int)(g * 6.f));
    }
    // Couleurs separees (rouge d'un cote, bleu de l'autre)
    if (g > 0.15f) {
        float dx = 2.f + 6.f * g * hash01(tick);
        BeginBlendMode(BLEND_ADDITIVE);
        drawSanta2D(sheet, col, 0, { r.x + dx, r.y, r.width, r.height }, 0.62f, { 255, 0, 0, (unsigned char)(120 * g) });
        drawSanta2D(sheet, col, 0, { r.x - dx, r.y, r.width, r.height }, 0.62f, { 0, 80, 255, (unsigned char)(120 * g) });
        EndBlendMode();
    }
    // Dechirures : bandes horizontales decalees
    bool tear = hash01(tick * 7 + 5) > 1.f - (0.15f + 0.6f * g);
    if (!tear) {
        drawSanta2D(sheet, col, 0, r, 0.62f);
        return;
    }
    int bands = 4;
    for (int b = 0; b < bands; ++b) {
        int y0 = (int)(r.y + r.height * b / bands), y1 = (int)(r.y + r.height * (b + 1) / bands);
        float dx = hash01(tick * 11 + b) > 0.5f ? (hash01(tick * 13 + b) - 0.5f) * 30.f * (0.3f + g) : 0.f;
        BeginScissorMode((int)r.x - 20, y0, (int)r.width + 40, y1 - y0);
        drawSanta2D(sheet, col, 0, { r.x + dx, r.y, r.width, r.height }, 0.62f);
        EndScissorMode();
    }
}
}

void santaCallStart(int lvl, int levelCount, float d)
{
    active = false;
    if (lvl < 0 || lvl >= (int)kCalls.size() || kCalls[lvl].empty()) return;
    level = lvl;
    // Le serveur plante de plus en plus jusqu'a la finale (derniere entree) ; le mode histoire vient apres
    // le boss : serveur redemarre, presque plus de glitchs
    const int finale = levelCount - 1;
    if (lvl >= finale) glitch = 1.f;
    else if (lvl >= finale - 4) glitch = 0.15f;
    else glitch = std::clamp(0.8f * (float)lvl / (float)(finale - 4), 0.f, 0.8f);
    delay = d;
    line = 0;
    lineTime = 0.f;
    openAnim = 0.f;
    closing = false;
    active = true;
}

void santaCallStop() { active = false; }

bool santaCallActive() { return active && delay <= 0.f; }

void santaCallUpdate(float dt, bool skip)
{
    if (!active) return;
    callClock += dt;
    if (delay > 0.f) {
        delay -= dt;
        if (delay <= 0.f) {
            playGlitchSfx(GLITCH_SFX_1, 1.3f - 0.4f * glitch);   // la liaison s'etablit
            startLine();
        }
        return;
    }
    if (closing) {
        openAnim -= dt / kOpenTime;
        if (openAnim <= 0.f) active = false;
        return;
    }
    openAnim = std::min(1.f, openAnim + dt / kOpenTime);
    lineTime += dt;
    float typed = (float)text(line).size() / kCharsPerSecond;
    if (skip) {
        if (lineTime < typed) lineTime = typed;      // finit la frappe
        else lineTime = lineDuration(line);          // ligne suivante
    }
    if (lineTime >= lineDuration(line)) {
        if (line + 1 < (int)lines().size()) {
            ++line;
            startLine();
        } else {
            closing = true;
            playGlitchSfx(GLITCH_SFX_4, 1.5f);   // fin de transmission
        }
    }
}

void santaCallDraw()
{
    if (!active || delay > 0.f) return;
    const float a = std::clamp(openAnim, 0.f, 1.f);
    if (a <= 0.f) return;
    const bool bad = evil(line);
    const int tick = (int)(callClock * 14.f);
    const float shake = bad ? 4.f : glitch * 2.f;
    const int x = 18 + (int)((hash01(tick) - 0.5f) * shake), y = GetScreenHeight() - kPanelH - 100;   // bas gauche, sous les bandeaux

    // Moniteur : bordure, voyant, ecran qui s'allume depuis une ligne
    Rectangle bezel = { (float)x, (float)y, (float)kPanelW, (float)kPanelH };
    DrawRectangleRounded(bezel, 0.08f, 6, { 28, 28, 36, 235 });
    DrawRectangleRoundedLinesEx(bezel, 0.08f, 6, 2.f, bad ? Color{ 255, 40, 120, 255 } : Color{ 200, 40, 50, 255 });
    float sh = (kPanelH - 20.f) * a;
    Rectangle scr = { x + 10.f, y + 10.f + (kPanelH - 20.f - sh) / 2.f, kPanelW - 20.f, std::max(2.f, sh) };
    Color top = bad ? Color{ 40, 0, 50, 255 } : Color{ 20, 40, 90, 255 };
    Color bot = bad ? Color{ 10, 0, 20, 255 } : Color{ 8, 14, 40, 255 };
    DrawRectangleGradientV((int)scr.x, (int)scr.y, (int)scr.width, (int)scr.height, top, bot);
    if (a < 1.f) {   // allumage / extinction : ligne blanche
        DrawRectangle((int)scr.x, (int)(scr.y + scr.height / 2 - 1), (int)scr.width, 2, { 255, 255, 255, 220 });
        return;
    }

    BeginScissorMode((int)scr.x, (int)scr.y, (int)scr.width, (int)scr.height);
    // Portrait a gauche, sur un halo
    Rectangle por = { scr.x + 6.f, scr.y + 4.f, 150.f, scr.height - 4.f };
    DrawCircleGradient((int)(por.x + por.width / 2), (int)(por.y + por.height * 0.55f), 70.f,
                       bad ? Color{ 160, 0, 120, 120 } : Color{ 255, 200, 120, 80 }, { 0, 0, 0, 0 });
    float typed = (float)text(line).size() / kCharsPerSecond;
    drawPortrait(por, bad, lineTime < typed);

    // Nom, texte qui s'ecrit (avec des lettres parasites selon le niveau)
    const float tx = scr.x + 168.f;
    const int tw = (int)(scr.x + scr.width - tx - 10.f);
    const char* name = bad ? "SANTA.EXE" : "PERE NOEL  -  EN DIRECT";
    DrawText(name, (int)tx, (int)scr.y + 10, kNameFont, bad ? Color{ 255, 60, 140, 255 } : Color{ 255, 110, 110, 255 });
    if (!bad && (int)(callClock * 2.f) % 2 == 0) DrawCircle((int)(scr.x + scr.width - 16), (int)scr.y + 17, 5.f, RED);   // voyant LIVE
    std::string full = text(line);
    int chars = std::min((int)full.size(), (int)(lineTime * kCharsPerSecond));
    float amount = bad ? 0.08f : glitch * glitch * 0.07f;   // lisible jusqu a la finale
    std::vector<std::string> rows = wrap(full, tw, kTextFont);
    int shown = 0, ly = (int)scr.y + 36;
    for (const std::string& r : rows) {
        int n = std::clamp(chars - shown, 0, (int)r.size());
        shown += (int)r.size() + 1;
        std::string part = corrupt(r.substr(0, n), amount, tick + ly);
        int ox = bad && hash01(tick * 5 + ly) > 0.7f ? (int)((hash01(tick + ly) - 0.5f) * 8.f) : 0;
        DrawText(part.c_str(), (int)tx + ox, ly, kTextFont, bad ? Color{ 220, 200, 255, 255 } : RAYWHITE);
        ly += kTextFont + 6;
    }
    // Lignes de balayage, parasites
    for (int sy = (int)scr.y; sy < (int)(scr.y + scr.height); sy += 3)
        DrawRectangle((int)scr.x, sy, (int)scr.width, 1, { 0, 0, 0, (unsigned char)(40 + 50 * glitch) });
    int blocks = (int)((bad ? 10.f : 6.f) * glitch);
    for (int i = 0; i < blocks; ++i) {
        if (hash01(tick * 17 + i) < 0.5f) continue;
        Color c = i % 3 == 0 ? Color{ 255, 0, 120, 140 } : i % 3 == 1 ? Color{ 0, 255, 200, 140 } : Color{ 255, 255, 255, 120 };
        DrawRectangle((int)(scr.x + hash01(tick * 19 + i) * scr.width), (int)(scr.y + hash01(tick * 23 + i) * scr.height),
                      (int)(10 + 60 * hash01(tick * 29 + i)), (int)(2 + 6 * hash01(tick * 31 + i)), c);
    }
    EndScissorMode();
    // Indice discret
    const char* hint = "Entree : passer";
    int hw = MeasureText(hint, 12);
    DrawText(hint, x + kPanelW - hw - 14, y + kPanelH - 18, 12, { 200, 200, 210, 160 });
}
