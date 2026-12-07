#include "glitches/screen_glitch.hpp"
#include <cmath>

namespace {
// --- Reglages ---
constexpr float kRampUp = 0.42f;     // fraction de la duree pour monter au maximum
constexpr float kHold = 0.14f;       // fraction de la duree au maximum (le niveau change au milieu)
constexpr float kPeakAt = kRampUp + kHold / 2.f;

// Tout l'effet est dans ce shader : uAmount (0 a 1) regle l'intensite, uTime l'animation.
// Les tirages aleatoires changent ~24 fois par seconde (saccades d'un signal qui decroche).
const char* kGlitchFs = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform float uTime;
uniform float uAmount;
uniform vec2 uRes;
out vec4 finalColor;

float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float hash1(float x) { return fract(sin(x * 91.345) * 47453.5453); }

vec3 tvBars(float x)
{
    int i = int(clamp(x, 0.0, 0.999) * 7.0);
    vec3 bars[7] = vec3[7](vec3(0.9), vec3(0.9, 0.9, 0.1), vec3(0.1, 0.9, 0.9), vec3(0.1, 0.9, 0.1),
                           vec3(0.9, 0.1, 0.9), vec3(0.9, 0.1, 0.1), vec3(0.1, 0.1, 0.9));
    return bars[i];
}

void main()
{
    float a = uAmount;
    float frame = floor(uTime * 24.0);
    vec2 uv = fragTexCoord;

    // Secousse et zoom saccades
    uv += (vec2(hash1(frame), hash1(frame + 7.0)) - 0.5) * 0.07 * a;
    uv = (uv - 0.5) * (1.0 - 0.06 * a * hash1(frame + 3.0)) + 0.5;
    // Image qui decroche verticalement par moments
    if (hash1(frame + 17.0) > 1.0 - 0.3 * a) uv.y = fract(uv.y + 0.15 * a * hash1(frame + 19.0));

    // Bandes horizontales decalees
    float bands = 14.0 + 40.0 * hash1(frame + 11.0);
    float band = floor(uv.y * bands);
    if (hash(vec2(band, frame)) > 1.0 - 0.65 * a)
        uv.x += (hash(vec2(band, frame + 1.0)) - 0.5) * 0.4 * a;

    // Blocs deplaces (compression video qui casse)
    vec2 grid = vec2(32.0, 18.0);
    vec2 cell = floor(uv * grid);
    if (hash(cell + frame) > 1.0 - 0.3 * a)
        uv += (vec2(hash(cell + frame + 2.0), hash(cell + frame + 5.0)) - 0.5) * 0.25 * a;

    // Trainees etirees (pixel sorting) : une colonne de pixels etalee sur la bande
    if (hash(vec2(band, frame + 9.0)) > 1.0 - 0.4 * a)
        uv.x = mix(uv.x, hash(vec2(band, frame + 4.0)), 0.9);

    // Separation des couleurs
    float split = (0.01 + 0.035 * hash1(frame + 13.0)) * a;
    vec2 dir = vec2(1.0, 0.2);
    vec3 col = vec3(texture(texture0, uv + dir * split).r,
                    texture(texture0, uv).g,
                    texture(texture0, uv - dir * split).b);
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) col = vec3(0.0);

    // Bandes aux couleurs inversees ou permutees, teinte magenta / cyan
    float cb = hash(vec2(band, frame + 21.0));
    if (cb > 1.0 - 0.15 * a) col = 1.0 - col;
    else if (cb > 1.0 - 0.35 * a) col = col.brg;
    col = mix(col, col * vec3(1.1, 0.45, 1.25) + vec3(0.08, 0.0, 0.14), 0.35 * a);

    // Couleurs reduites (posterisation), plus forte au pic
    float levels = mix(64.0, 5.0, a * a);
    col = floor(col * levels) / levels;

    // Mire TV qui clignote au pic
    if (a > 0.8 && hash1(frame + 31.0) > 0.65) col = mix(col, tvBars(fragTexCoord.x), 0.6);

    // Lignes de balayage et bruit
    col *= 1.0 - 0.3 * a * step(0.5, fract(fragTexCoord.y * uRes.y * 0.5));
    col += (hash(fragTexCoord * uRes + frame) - 0.5) * 0.3 * a;

    finalColor = vec4(col, 1.0) * colDiffuse * fragColor;
}
)";

Shader shader{};
int locTime = -1, locAmount = -1, locRes = -1;
RenderTexture2D target{};
float duration = 0.f, elapsed = 0.f;
bool active = false, peakDone = false;

float smooth(float e0, float e1, float x)
{
    float t = (x - e0) / (e1 - e0);
    t = t < 0.f ? 0.f : t > 1.f ? 1.f : t;
    return t * t * (3.f - 2.f * t);
}

// Intensite : montee, palier au maximum, retombee
float amount()
{
    if (!active || duration <= 0.f) return 0.f;
    float p = elapsed / duration;
    if (p < kRampUp) return smooth(0.f, kRampUp, p);
    if (p < kRampUp + kHold) return 1.f;
    return 1.f - smooth(kRampUp + kHold, 1.f, p);
}
}

void loadScreenGlitch()
{
    shader = LoadShaderFromMemory(nullptr, kGlitchFs);
    locTime = GetShaderLocation(shader, "uTime");
    locAmount = GetShaderLocation(shader, "uAmount");
    locRes = GetShaderLocation(shader, "uRes");
}

void unloadScreenGlitch()
{
    if (target.id != 0) UnloadRenderTexture(target);
    target = {};
    UnloadShader(shader);
    shader = {};
}

void startScreenGlitch(float d)
{
    duration = d;
    elapsed = 0.f;
    active = true;
    peakDone = false;
}

void updateScreenGlitch(float dt)
{
    if (!active) return;
    elapsed += dt;
    if (elapsed >= duration) active = false;
}

bool screenGlitchActive() { return active; }

bool screenGlitchPeakReached()
{
    if (peakDone || duration <= 0.f || elapsed < kPeakAt * duration) return false;
    peakDone = true;
    return true;
}

void beginScreenGlitch()
{
    int w = GetScreenWidth(), h = GetScreenHeight();
    if (target.id == 0 || target.texture.width != w || target.texture.height != h) {
        if (target.id != 0) UnloadRenderTexture(target);
        target = LoadRenderTexture(w, h);
    }
    BeginTextureMode(target);
}

void endScreenGlitch()
{
    EndTextureMode();
    float w = (float)target.texture.width, h = (float)target.texture.height;
    float t = (float)GetTime(), a = amount();
    Vector2 res = { w, h };
    SetShaderValue(shader, locTime, &t, SHADER_UNIFORM_FLOAT);
    SetShaderValue(shader, locAmount, &a, SHADER_UNIFORM_FLOAT);
    SetShaderValue(shader, locRes, &res, SHADER_UNIFORM_VEC2);
    ClearBackground(BLACK);
    BeginShaderMode(shader);
    DrawTextureRec(target.texture, { 0.f, 0.f, w, -h }, { 0.f, 0.f }, WHITE);   // texture de rendu : a l'envers
    EndShaderMode();
}
