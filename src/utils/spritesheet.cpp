#include "utils/spritesheet.hpp"
#include "rlgl.h"

namespace {
// --- Detection des frames ---
constexpr unsigned char kOpaque = 128;   // alpha a partir duquel un pixel fait partie d'un sprite
constexpr int kMinPixels = 3;            // pixels opaques mini pour qu'une ligne/colonne compte (ignore les poussieres)
constexpr int kMergeGap = 6;             // trous plus petits fusionnes (bout de bonnet detache, grelot...)
constexpr int kMinSpan = 12;             // bandes plus fines ignorees (traces parasites)
// --- Atlas ---
constexpr int kPadding = 16;             // marge transparente autour de chaque frame (mipmaps)

// Shader qui jette les pixels transparents : sinon le rectangle du billboard ecrit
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
std::vector<Span> findSpans(const std::vector<int>& profile)
{
    std::vector<Span> raw;
    int n = (int)profile.size();
    for (int i = 0; i < n;) {
        if (profile[i] < kMinPixels) { ++i; continue; }
        int b = i;
        while (i < n && profile[i] >= kMinPixels) ++i;
        if (!raw.empty() && b - raw.back().end < kMergeGap) raw.back().end = i;
        else raw.push_back({ b, i });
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

// Rectangles des frames dans l'image source, index ligne * cols + colonne
std::vector<Rectangle> detectFrames(const Color* px, int w, int h, int cols, int rows, const char* path)
{
    auto opaque = [&](int x, int y) { return px[y * w + x].a >= kOpaque; };

    std::vector<int> perLine(h, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) perLine[y] += opaque(x, y);
    std::vector<Span> bands = findSpans(perLine);
    if ((int)bands.size() != rows) {
        TraceLog(LOG_WARNING, "SPRITE: %s : %d lignes trouvees au lieu de %d, grille reguliere",
                 path, (int)bands.size(), rows);
        bands = uniformSpans(0, h, rows);
    }

    std::vector<Rectangle> frames;
    for (int r = 0; r < rows; ++r) {
        const Span& band = bands[r];
        std::vector<int> perCol(w, 0);
        for (int y = band.begin; y < band.end; ++y)
            for (int x = 0; x < w; ++x) perCol[x] += opaque(x, y);
        std::vector<Span> cells = findSpans(perCol);
        if ((int)cells.size() != cols) {
            TraceLog(LOG_WARNING, "SPRITE: %s ligne %d : %d sprites trouves au lieu de %d, grille reguliere",
                     path, r, (int)cells.size(), cols);
            cells = uniformSpans(0, w, cols);
        }
        for (const Span& c : cells)
            frames.push_back({ (float)c.begin, (float)band.begin,
                               (float)(c.end - c.begin), (float)(band.end - band.begin) });
    }
    return frames;
}

// Hauteur reelle du sprite au repos : la frame 0 sans ses lignes vides
float spriteHeight(const Color* px, int w, Rectangle f)
{
    int top = (int)f.y, bottom = (int)(f.y + f.height) - 1;
    auto lineEmpty = [&](int y) {
        int n = 0;
        for (int x = (int)f.x; x < (int)(f.x + f.width); ++x) n += px[y * w + x].a >= kOpaque;
        return n < kMinPixels;
    };
    while (top < bottom && lineEmpty(top)) ++top;
    while (bottom > top && lineEmpty(bottom)) --bottom;
    return (float)(bottom - top + 1);
}
}

SpriteSheet loadSpriteSheet(const char* path, int cols, int rows, float alphaCut)
{
    SpriteSheet s;
    s.cols = cols > 0 ? cols : 1;
    s.rows = rows > 0 ? rows : 1;

    Image src = LoadImage(path);
    s.ok = src.data != nullptr;
    if (!s.ok) {
        TraceLog(LOG_WARNING, "SPRITE: %s introuvable, damier magenta de repli", path);
        src = GenImageChecked(s.cols * 32, s.rows * 32, 16, 16, MAGENTA, BLACK);
    }
    ImageFormat(&src, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    ImageAlphaClear(&src, BLANK, alphaCut);

    Color* px = LoadImageColors(src);
    std::vector<Rectangle> found = detectFrames(px, src.width, src.height, s.cols, s.rows, path);
    s.refHeight = spriteHeight(px, src.width, found[0]);
    UnloadImageColors(px);

    // Atlas : une case par frame, assez grande pour la plus grosse, marge transparente autour
    float cellW = 0, cellH = 0;
    for (const Rectangle& f : found) {
        if (f.width > cellW) cellW = f.width;
        if (f.height > cellH) cellH = f.height;
    }
    int stepX = (int)cellW + 2 * kPadding, stepY = (int)cellH + 2 * kPadding;
    Image atlas = GenImageColor(stepX * s.cols, stepY * s.rows, BLANK);
    for (int i = 0; i < (int)found.size(); ++i) {
        Rectangle dst = { (float)((i % s.cols) * stepX + kPadding), (float)((i / s.cols) * stepY + kPadding),
                          found[i].width, found[i].height };
        ImageDraw(&atlas, src, found[i], dst, WHITE);
        s.frames.push_back(dst);
    }
    UnloadImage(src);

    s.texture = LoadTextureFromImage(atlas);
    UnloadImage(atlas);
    // Mipmaps : planche haute resolution affichee en petit, sans scintillement
    GenTextureMipmaps(&s.texture);
    SetTextureFilter(s.texture, TEXTURE_FILTER_TRILINEAR);

    if (sheetsLoaded++ == 0) alphaShader = LoadShaderFromMemory(nullptr, kAlphaDiscardFs);
    return s;
}

void unloadSpriteSheet(SpriteSheet& s)
{
    if (s.texture.id == 0) return;
    UnloadTexture(s.texture);
    s.texture = {};
    s.frames.clear();
    if (--sheetsLoaded == 0) UnloadShader(alphaShader);
}

Rectangle spriteFrame(const SpriteSheet& s, int col, int row)
{
    int i = row * s.cols + col;
    if (i < 0 || i >= (int)s.frames.size()) return { 0, 0, 0, 0 };
    return s.frames[i];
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
    Rectangle src = spriteFrame(s, col, row);
    if (s.texture.id == 0 || src.width <= 0) return;
    float m = height / s.refHeight;   // metres par pixel
    Vector2 size = { src.width * m, src.height * m };
    Vector2 origin = { size.x / 2.f, 0.f };   // bas-centre de la frame sur `feet`
    BeginShaderMode(alphaShader);
    // Visible des deux cotes : un sprite retourne (up vers le bas) inverse l'ordre des sommets
    rlDisableBackfaceCulling();
    DrawBillboardPro(camera, s.texture, src, feet, up, size, origin, 0.f, tint);
    rlDrawRenderBatchActive();   // dessine avant de reactiver le culling
    rlEnableBackfaceCulling();
    EndShaderMode();
}
