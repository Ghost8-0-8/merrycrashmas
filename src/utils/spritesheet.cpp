#include "utils/spritesheet.hpp"
#include "rlgl.h"
#include <cmath>
#include <deque>

namespace {
// --- Detection des frames ---
constexpr unsigned char kOpaque = 128;   // alpha a partir duquel un pixel fait partie d'un sprite
constexpr int kMinPixels = 3;            // pixels opaques mini pour qu'une ligne/colonne compte (ignore les poussieres)
constexpr int kMergeGap = 6;             // trous plus petits fusionnes (bout de bonnet detache, grelot...)
constexpr int kMinSpan = 12;             // bandes plus fines ignorees (traces parasites)
// --- Atlas ---
constexpr int kPadding = 16;             // marge transparente autour de chaque frame (mipmaps)

// Shader qui jette les pixels transparents : sinon le rectangle du sprite ecrit
// dans le z-buffer et cache ce qui est dessine derriere lui ensuite.
const char* kAlphaDiscardFs = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
out vec4 finalColor;
void main()
{
    vec4 c = texture(texture0, fragTexCoord) * colDiffuse * fragColor;
    if (c.a < 0.5) discard;
    finalColor = c;
}
)";

Shader alphaShader{};
int sheetsLoaded = 0;   // le shader vit tant qu'au moins une planche est chargee

struct Span { int begin, end; };   // [begin, end[

// Plages ou profile >= kMinPixels, petits trous fusionnes, plages trop fines ignorees
std::vector<Span> findSpans(const std::vector<int>& profile, int offset)
{
    std::vector<Span> raw;
    int n = (int)profile.size();
    for (int i = 0; i < n;) {
        if (profile[i] < kMinPixels) { ++i; continue; }
        int b = i;
        while (i < n && profile[i] >= kMinPixels) ++i;
        if (!raw.empty() && b + offset - raw.back().end < kMergeGap) raw.back().end = i + offset;
        else raw.push_back({ b + offset, i + offset });
    }
    std::vector<Span> out;
    for (const Span& s : raw)
        if (s.end - s.begin >= kMinSpan) out.push_back(s);
    return out;
}

// Decoupe reguliere de [begin, end[ en n morceaux (repli si la detection echoue)
std::vector<Span> uniformSpans(int begin, int end, int n)
{
    std::vector<Span> out;
    for (int i = 0; i < n; ++i)
        out.push_back({ begin + (end - begin) * i / n, begin + (end - begin) * (i + 1) / n });
    return out;
}

struct Pixels {
    const Color* px;
    int w, h;
    bool opaque(int x, int y) const { return px[y * w + x].a >= kOpaque; }
};

// Zone limitee a l'image, en entiers
void clampArea(const Pixels& p, Rectangle a, int& x0, int& y0, int& x1, int& y1)
{
    x0 = (int)a.x; y0 = (int)a.y; x1 = (int)(a.x + a.width); y1 = (int)(a.y + a.height);
    if (a.width <= 0 || a.height <= 0) { x0 = 0; y0 = 0; x1 = p.w; y1 = p.h; }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > p.w) x1 = p.w;
    if (y1 > p.h) y1 = p.h;
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
}

// Rectangles des frames d'une grille dans `area`, index ligne * cols + colonne
std::vector<Rectangle> detectGrid(const Pixels& p, Rectangle area, int cols, int rows, const char* path)
{
    int x0, y0, x1, y1;
    clampArea(p, area, x0, y0, x1, y1);

    std::vector<int> perLine(y1 - y0, 0);
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) perLine[y - y0] += p.opaque(x, y);
    std::vector<Span> bands = findSpans(perLine, y0);
    if ((int)bands.size() != rows) {
        TraceLog(LOG_WARNING, "SPRITE: %s : %d lignes trouvees au lieu de %d, grille reguliere",
                 path, (int)bands.size(), rows);
        bands = uniformSpans(y0, y1, rows);
    }

    std::vector<Rectangle> frames;
    for (int r = 0; r < rows; ++r) {
        const Span& band = bands[r];
        std::vector<int> perCol(x1 - x0, 0);
        for (int y = band.begin; y < band.end; ++y)
            for (int x = x0; x < x1; ++x) perCol[x - x0] += p.opaque(x, y);
        std::vector<Span> cells = findSpans(perCol, x0);
        if ((int)cells.size() != cols) {
            TraceLog(LOG_WARNING, "SPRITE: %s ligne %d : %d sprites trouves au lieu de %d, grille reguliere",
                     path, r, (int)cells.size(), cols);
            cells = uniformSpans(x0, x1, cols);
        }
        for (const Span& c : cells)
            frames.push_back({ (float)c.begin, (float)band.begin,
                               (float)(c.end - c.begin), (float)(band.end - band.begin) });
    }
    return frames;
}

// Zone resserree sur son contenu opaque (lignes/colonnes de moins de kMinPixels ignorees)
Rectangle trim(const Pixels& p, Rectangle area)
{
    int x0, y0, x1, y1;
    clampArea(p, area, x0, y0, x1, y1);
    auto rowFull = [&](int y) { int n = 0; for (int x = x0; x < x1; ++x) n += p.opaque(x, y); return n >= kMinPixels; };
    auto colFull = [&](int x) { int n = 0; for (int y = y0; y < y1; ++y) n += p.opaque(x, y); return n >= kMinPixels; };
    while (y0 < y1 && !rowFull(y0)) ++y0;
    while (y1 > y0 && !rowFull(y1 - 1)) --y1;
    while (x0 < x1 && !colFull(x0)) ++x0;
    while (x1 > x0 && !colFull(x1 - 1)) --x1;
    if (x1 <= x0 || y1 <= y0) return area;   // zone vide : on la garde telle quelle
    return { (float)x0, (float)y0, (float)(x1 - x0), (float)(y1 - y0) };
}

// Retire le fond sombre opaque d'une zone (voir BackdropKey), par remplissage depuis ses bords
void removeBackdrop(Image& img, Rectangle area, const BackdropKey& key)
{
    Color* px = (Color*)img.data;   // image en R8G8B8A8 (loadSource)
    int x0 = (int)area.x, y0 = (int)area.y;
    int x1 = (int)(area.x + area.width), y1 = (int)(area.y + area.height);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > img.width) x1 = img.width;
    if (y1 > img.height) y1 = img.height;
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;
    int keepFrom = y1 - (int)(key.keepBottom * h);

    auto isBackdrop = [&](int x, int y) {
        const Color& c = px[y * img.width + x];
        if (c.a == 0) return true;
        if (y >= keepFrom) return false;
        int v = c.r > c.g ? (c.r > c.b ? c.r : c.b) : (c.g > c.b ? c.g : c.b);
        if (v < key.darkMax && c.g < c.r * key.greenRatio) return true;                       // fond sombre
        return c.r > c.g && c.g > c.b && c.g < 0.8f * c.r && v < 140 && c.b < 0.45f * c.r;   // lueur orangee
    };

    std::vector<unsigned char> seen(w * h, 0);
    std::deque<int> todo;
    for (int x = 0; x < w; ++x) { todo.push_back(x); todo.push_back((h - 1) * w + x); }
    for (int y = 0; y < h; ++y) { todo.push_back(y * w); todo.push_back(y * w + w - 1); }
    while (!todo.empty()) {
        int k = todo.front();
        todo.pop_front();
        if (seen[k]) continue;
        int x = k % w, y = k / w;
        if (!isBackdrop(x0 + x, y0 + y)) continue;
        seen[k] = 1;
        px[(y0 + y) * img.width + x0 + x] = BLANK;
        if (x > 0) todo.push_back(k - 1);
        if (x < w - 1) todo.push_back(k + 1);
        if (y > 0) todo.push_back(k - w);
        if (y < h - 1) todo.push_back(k + w);
    }
}

// Charge l'image (ou un damier magenta), nettoie l'alpha et donne acces aux pixels
Image loadSource(const char* path, float alphaCut, bool& ok)
{
    Image img = LoadImage(path);
    ok = img.data != nullptr;
    if (!ok) {
        TraceLog(LOG_WARNING, "SPRITE: %s introuvable, damier magenta de repli", path);
        img = GenImageChecked(256, 256, 32, 32, MAGENTA, BLACK);
    }
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    ImageAlphaClear(&img, BLANK, alphaCut);
    return img;
}

// Recopie les frames de `src` dans un atlas a cases regulieres avec marge, puis l'envoie au GPU
void buildAtlas(SpriteSheet& s, const Image& src, const std::vector<Rectangle>& found)
{
    float cellW = 0, cellH = 0;
    for (const Rectangle& f : found) {
        if (f.width > cellW) cellW = f.width;
        if (f.height > cellH) cellH = f.height;
    }
    int stepX = (int)cellW + 2 * kPadding, stepY = (int)cellH + 2 * kPadding;
    Image atlas = GenImageColor(stepX * s.cols, stepY * s.rows, BLANK);
    s.frames.clear();
    for (int i = 0; i < (int)found.size(); ++i) {
        Rectangle dst = { (float)((i % s.cols) * stepX + kPadding), (float)((i / s.cols) * stepY + kPadding),
                          found[i].width, found[i].height };
        ImageDraw(&atlas, src, found[i], dst, WHITE);
        s.frames.push_back(dst);
    }

    s.texture = LoadTextureFromImage(atlas);
    UnloadImage(atlas);
    // Mipmaps : planche haute resolution affichee en petit, sans scintillement
    GenTextureMipmaps(&s.texture);
    SetTextureFilter(s.texture, TEXTURE_FILTER_TRILINEAR);

    if (sheetsLoaded++ == 0) alphaShader = LoadShaderFromMemory(nullptr, kAlphaDiscardFs);
}

// Index de frame valide, ou -1
int frameIndex(const SpriteSheet& s, int col, int row)
{
    int i = row * s.cols + col;
    return (s.texture.id != 0 && col >= 0 && col < s.cols && i >= 0 && i < (int)s.frames.size()) ? i : -1;
}

// Dessine un quad texture (coins dans l'ordre bas-gauche, bas-droite, haut-droite, haut-gauche)
void drawQuad(const SpriteSheet& s, Rectangle src, const Vector3 c[4], Color tint)
{
    float tw = (float)s.texture.width, th = (float)s.texture.height;
    float u0 = src.x / tw, u1 = (src.x + src.width) / tw;
    float v0 = src.y / th, v1 = (src.y + src.height) / th;
    const float uv[4][2] = { { u0, v1 }, { u1, v1 }, { u1, v0 }, { u0, v0 } };

    BeginShaderMode(alphaShader);
    rlDisableBackfaceCulling();   // visible des deux cotes, meme retourne
    rlSetTexture(s.texture.id);
    rlBegin(RL_QUADS);
    rlColor4ub(tint.r, tint.g, tint.b, tint.a);
    for (int i = 0; i < 4; ++i) {
        rlTexCoord2f(uv[i][0], uv[i][1]);
        rlVertex3f(c[i].x, c[i].y, c[i].z);
    }
    rlEnd();
    rlSetTexture(0);
    rlDrawRenderBatchActive();    // dessine avant de reactiver le culling
    rlEnableBackfaceCulling();
    EndShaderMode();
}

Vector3 normalized(Vector3 v)
{
    float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return l > 0 ? Vector3{ v.x / l, v.y / l, v.z / l } : Vector3{ 1.f, 0.f, 0.f };
}

// Quad de la frame i : bas-centre sur feet, axes right/up (normalises), echelle par refHeights
void drawFrame(const SpriteSheet& s, int i, Vector3 feet, float height, Vector3 right, Vector3 up, Color tint)
{
    Rectangle src = s.frames[i];
    float m = height / s.refHeights[i];   // metres par pixel
    float hw = src.width * m / 2.f, h = src.height * m;
    right = normalized(right);
    up = normalized(up);
    Vector3 c[4] = {
        { feet.x - right.x * hw, feet.y - right.y * hw, feet.z - right.z * hw },
        { feet.x + right.x * hw, feet.y + right.y * hw, feet.z + right.z * hw },
        { feet.x + right.x * hw + up.x * h, feet.y + right.y * hw + up.y * h, feet.z + right.z * hw + up.z * h },
        { feet.x - right.x * hw + up.x * h, feet.y - right.y * hw + up.y * h, feet.z - right.z * hw + up.z * h },
    };
    drawQuad(s, src, c, tint);
}
}

SpriteSheet loadSpriteSheet(const char* path, int cols, int rows, float alphaCut, Rectangle area)
{
    SpriteSheet s;
    s.cols = cols > 0 ? cols : 1;
    s.rows = rows > 0 ? rows : 1;

    Image src = loadSource(path, alphaCut, s.ok);
    Color* px = LoadImageColors(src);
    Pixels p = { px, src.width, src.height };
    std::vector<Rectangle> found = detectGrid(p, s.ok ? area : Rectangle{}, s.cols, s.rows, path);
    // Echelle commune : la hauteur reelle du sprite au repos (frame 0 sans ses lignes vides)
    float ref = trim(p, found[0]).height;
    UnloadImageColors(px);

    s.refHeights.assign(found.size(), ref);
    buildAtlas(s, src, found);
    UnloadImage(src);
    return s;
}

SpriteSheet loadSpriteAtlas(const char* path, const std::vector<Rectangle>& regions, float alphaCut,
                            const BackdropKey* backdrop)
{
    SpriteSheet s;
    s.cols = regions.empty() ? 1 : (int)regions.size();
    s.rows = 1;

    Image src = loadSource(path, alphaCut, s.ok);
    if (s.ok && backdrop)
        for (const Rectangle& r : regions) removeBackdrop(src, r, *backdrop);
    Color* px = LoadImageColors(src);
    Pixels p = { px, src.width, src.height };
    std::vector<Rectangle> found;
    for (const Rectangle& r : regions) found.push_back(s.ok ? trim(p, r) : Rectangle{ 0, 0, 256, 256 });
    if (found.empty()) found.push_back({ 0, 0, (float)src.width, (float)src.height });
    UnloadImageColors(px);

    for (const Rectangle& f : found) s.refHeights.push_back(f.height);
    buildAtlas(s, src, found);
    UnloadImage(src);
    return s;
}

void unloadSpriteSheet(SpriteSheet& s)
{
    if (s.texture.id == 0) return;
    UnloadTexture(s.texture);
    s.texture = {};
    s.frames.clear();
    s.refHeights.clear();
    if (--sheetsLoaded == 0) UnloadShader(alphaShader);
}

Rectangle spriteFrame(const SpriteSheet& s, int col, int row)
{
    int i = frameIndex(s, col, row);
    return i < 0 ? Rectangle{ 0, 0, 0, 0 } : s.frames[i];
}

int spriteAnimFrame(const SpriteAnim& a, float time)
{
    if (a.frames <= 1 || time < 0.f) return 0;
    int f = (int)(time * a.fps);
    return a.loop ? f % a.frames : (f < a.frames ? f : a.frames - 1);
}

void drawSpriteBillboard(const Camera3D& camera, const SpriteSheet& s, int col, int row,
                         Vector3 feet, float height, Vector3 up, Color tint)
{
    int i = frameIndex(s, col, row);
    if (i < 0) return;
    // Droite de l'ecran = avant de la camera ^ haut de la camera
    Vector3 f = { camera.target.x - camera.position.x, camera.target.y - camera.position.y,
                  camera.target.z - camera.position.z };
    Vector3 u = camera.up;
    Vector3 right = { f.y * u.z - f.z * u.y, f.z * u.x - f.x * u.z, f.x * u.y - f.y * u.x };
    drawFrame(s, i, feet, height, right, up, tint);
}

void drawSpriteQuad(const SpriteSheet& s, int col, int row, Vector3 feet, float height,
                    Vector3 right, Vector3 up, Color tint)
{
    int i = frameIndex(s, col, row);
    if (i < 0) return;
    drawFrame(s, i, feet, height, right, up, tint);
}
