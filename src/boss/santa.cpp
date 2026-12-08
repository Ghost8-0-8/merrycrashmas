#include "boss/santa.hpp"
#include "utils/spritesheet.hpp"
#include <algorithm>
#include <vector>

namespace {
// Zones de chaque image (mesurees sur les planches, resserrees au chargement), ligne par ligne
using Row = std::vector<Rectangle>;
const std::vector<Row> kNormalRows = {
    { { 42, 8, 154, 181 }, { 238, 6, 150, 183 }, { 425, 6, 157, 184 }, { 617, 7, 153, 183 },
      { 811, 7, 164, 183 }, { 1001, 7, 150, 181 }, { 1197, 7, 170, 181 }, { 1386, 18, 141, 170 } },
    { { 36, 201, 144, 179 }, { 238, 203, 142, 178 }, { 429, 204, 144, 175 }, { 617, 201, 141, 178 },
      { 806, 201, 148, 180 }, { 1007, 204, 136, 176 }, { 1194, 205, 135, 172 }, { 1371, 204, 148, 175 } },
    { { 31, 387, 176, 169 }, { 235, 393, 158, 164 }, { 425, 393, 174, 170 }, { 623, 392, 155, 171 },
      { 808, 398, 171, 162 }, { 1004, 399, 157, 166 }, { 1194, 400, 142, 169 }, { 1365, 397, 156, 173 } },
    { { 36, 572, 162, 163 }, { 242, 571, 153, 168 }, { 428, 570, 156, 177 }, { 614, 571, 157, 171 },
      { 807, 569, 157, 168 }, { 1001, 582, 132, 166 }, { 1172, 585, 149, 162 }, { 1349, 577, 160, 171 } },
    { { 30, 748, 160, 156 }, { 220, 752, 164, 152 }, { 418, 750, 154, 153 }, { 614, 747, 143, 157 },
      { 813, 749, 133, 155 }, { 1012, 753, 143, 151 }, { 1197, 750, 142, 155 }, { 1363, 750, 141, 149 } },
    { { 18, 930, 178, 87 }, { 287, 905, 219, 115 }, { 593, 906, 161, 116 }, { 913, 911, 136, 111 },
      { 1159, 913, 125, 109 }, { 1363, 900, 141, 122 } },
};
const std::vector<Row> kCorruptRows = {
    { { 30, 9, 188, 204 }, { 251, 12, 191, 200 }, { 485, 11, 168, 201 }, { 693, 11, 199, 199 },
      { 913, 12, 210, 200 }, { 1146, 14, 191, 198 }, { 1331, 17, 191, 195 } },
    { { 30, 230, 156, 195 }, { 249, 229, 183, 195 }, { 490, 229, 158, 194 }, { 708, 227, 173, 198 },
      { 924, 228, 201, 190 }, { 1164, 233, 179, 193 }, { 1355, 234, 163, 194 } },
    { { 18, 430, 201, 192 }, { 236, 439, 207, 188 }, { 473, 440, 209, 192 }, { 713, 444, 171, 187 },
      { 908, 440, 207, 187 }, { 1150, 436, 184, 205 }, { 1342, 449, 168, 183 } },
    { { 20, 647, 185, 191 }, { 224, 649, 210, 191 }, { 471, 647, 199, 189 }, { 702, 632, 169, 211 },
      { 909, 638, 193, 209 }, { 1136, 652, 165, 181 }, { 1343, 645, 173, 197 } },
    { { 21, 882, 205, 115 }, { 252, 882, 211, 110 }, { 493, 876, 237, 127 }, { 745, 881, 223, 117 },
      { 999, 886, 212, 120 }, { 1257, 859, 250, 153 } },
};
const char* const kPaths[SANTA_SHEET_COUNT] = { "assets/perenoel.png", "assets/perenoelcorro.png" };
const std::vector<Row>* const kRows[SANTA_SHEET_COUNT] = { &kNormalRows, &kCorruptRows };

SpriteSheet sheets[SANTA_SHEET_COUNT];
std::vector<int> firstOfRow[SANTA_SHEET_COUNT];   // index de la premiere image de chaque ligne
bool loaded = false;

int frameIndex(SantaSheet s, int col, int row)
{
    const auto& rows = *kRows[s];
    if (!sheets[s].ok || row < 0 || row >= (int)rows.size()) return -1;
    int n = (int)rows[row].size();
    if (col < 0) col = 0;
    if (col >= n) col = n - 1;
    int i = firstOfRow[s][row] + col;
    return i < (int)sheets[s].frames.size() ? i : -1;
}
}

void loadSanta()
{
    if (loaded || !IsWindowReady()) return;   // banc de test sans fenetre : pas de texture (silhouette magenta)
    for (int s = 0; s < SANTA_SHEET_COUNT; ++s) {
        std::vector<Rectangle> regions;
        firstOfRow[s].clear();
        for (const Row& r : *kRows[s]) {
            firstOfRow[s].push_back((int)regions.size());
            regions.insert(regions.end(), r.begin(), r.end());
        }
        sheets[s] = loadSpriteAtlas(kPaths[s], regions, 0.5f);
        if (!sheets[s].ok) TraceLog(LOG_WARNING, "SANTA planche introuvable : %s", kPaths[s]);
    }
    loaded = true;
}

void unloadSanta()
{
    if (!loaded) return;
    for (SpriteSheet& s : sheets) unloadSpriteSheet(s);
    loaded = false;
}

int santaFrames(SantaSheet sheet, int row)
{
    const auto& rows = *kRows[sheet];
    if (!sheets[sheet].ok || row < 0 || row >= (int)rows.size()) return 0;
    return (int)rows[row].size();
}

void drawSanta(const Camera3D& cam, SantaSheet sheet, int col, int row, Vector3 feet, float height,
               bool flip, Color tint)
{
    int i = frameIndex(sheet, col, row);
    int ref = frameIndex(sheet, 0, 0);   // Pere Noel debout : donne l'echelle
    if (i < 0 || ref < 0) {   // planche absente : silhouette magenta
        DrawCube({ feet.x, feet.y + height / 2, feet.z }, height * 0.5f, height, height * 0.5f, MAGENTA);
        return;
    }
    const SpriteSheet& s = sheets[sheet];
    // drawSpriteQuad met la hauteur de l'image elle-meme a `height` : on la rapporte a l'image debout
    float h = height * s.frames[i].height / s.frames[ref].height;
    Vector3 f = { cam.target.x - cam.position.x, cam.target.y - cam.position.y, cam.target.z - cam.position.z };
    Vector3 u = cam.up;
    Vector3 right = { f.y * u.z - f.z * u.y, f.z * u.x - f.x * u.z, f.x * u.y - f.y * u.x };
    if (flip) right = { -right.x, -right.y, -right.z };   // quad retourne (visible des deux cotes)
    drawSpriteQuad(s, i, 0, feet, h, right, { 0.f, 1.f, 0.f }, tint);
}

void drawSanta2D(SantaSheet sheet, int col, int row, Rectangle dest, float keep, Color tint)
{
    int i = frameIndex(sheet, col, row);
    if (i < 0) { DrawRectangleRec(dest, MAGENTA); return; }
    const SpriteSheet& s = sheets[sheet];
    Rectangle src = s.frames[i];
    src.height *= keep;
    float k = std::min(dest.width / src.width, dest.height / src.height);
    float w = src.width * k, h = src.height * k;
    DrawTexturePro(s.texture, src, { dest.x + (dest.width - w) / 2.f, dest.y + dest.height - h, w, h }, { 0, 0 }, 0.f, tint);
}

void drawSantaFixed(SantaSheet sheet, int col, int row, Vector3 feet, float height, Vector3 right, Color tint)
{
    int i = frameIndex(sheet, col, row);
    int ref = frameIndex(sheet, 0, 0);
    if (i < 0 || ref < 0) return;
    const SpriteSheet& s = sheets[sheet];
    drawSpriteQuad(s, i, 0, feet, height * s.frames[i].height / s.frames[ref].height, right, { 0.f, 1.f, 0.f }, tint);
}
