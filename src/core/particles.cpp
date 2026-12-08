#include "core/particles.hpp"
#include "rlgl.h"
#include <cmath>

namespace {
float frand() { return GetRandomValue(0, 10000) / 10000.f; }
float frand(float a, float b) { return a + (b - a) * frand(); }

Vector3 randomUnit()
{
    // Direction uniforme sur la sphere
    float z = frand(-1.f, 1.f), a = frand(0.f, 2.f * PI);
    float r = std::sqrt(1.f - z * z);
    return { r * std::cos(a), z, r * std::sin(a) };
}

Color lerpColor(Color a, Color b, float t)
{
    return { (unsigned char)(a.r + (b.r - a.r) * t), (unsigned char)(a.g + (b.g - a.g) * t),
             (unsigned char)(a.b + (b.b - a.b) * t), (unsigned char)(a.a + (b.a - a.a) * t) };
}

const Color kConfetti[] = { { 255, 60, 60, 255 }, { 60, 220, 90, 255 }, { 255, 210, 50, 255 },
                            { 80, 160, 255, 255 }, { 255, 120, 220, 255 }, { 255, 255, 255, 255 } };
}

Particles& particles()
{
    static Particles p;
    return p;
}

void Particles::burst(Vector3 at, const Burst& b)
{
    float len = std::sqrt(b.dir.x * b.dir.x + b.dir.y * b.dir.y + b.dir.z * b.dir.z);
    Vector3 d = len > 0 ? Vector3{ b.dir.x / len, b.dir.y / len, b.dir.z / len } : Vector3{ 0, 1, 0 };
    for (int i = 0; i < b.count; ++i) {
        P& p = pool[count < (int)(sizeof(pool) / sizeof(pool[0])) ? count++ : GetRandomValue(0, count - 1)];
        Vector3 r = randomUnit();
        Vector3 v = { d.x + (r.x - d.x) * b.spread, d.y + (r.y - d.y) * b.spread, d.z + (r.z - d.z) * b.spread };
        float s = b.speed * frand(0.5f, 1.f);
        Vector3 j = randomUnit();
        float jr = b.jitter * frand();
        p.pos = { at.x + j.x * jr, at.y + j.y * jr, at.z + j.z * jr };
        p.vel = { v.x * s, v.y * s, v.z * s };
        p.color = b.rainbow ? kConfetti[GetRandomValue(0, 5)]
                : b.color2.a > 0 ? lerpColor(b.color, b.color2, frand()) : b.color;
        p.maxLife = p.life = b.life * frand(0.7f, 1.3f);
        p.size = b.size * frand(0.6f, 1.2f);
        p.gravity = b.gravity;
        p.drag = b.drag;
        p.glow = b.glow;
    }
}

void Particles::update(float dt, float gravitySign, bool frozen)
{
    // THREAD_DEADLOCK : particules et neige suspendues en l'air. Les particules s'eteignent quand meme
    // sur place : sinon le nuage d'un bug active pendant le gel cache le lutin tant que le gel dure
    if (!frozen) clock += dt;
    for (int i = 0; i < count;) {
        P& p = pool[i];
        p.life -= dt;
        if (p.life <= 0.f) { p = pool[--count]; continue; }
        if (frozen) { ++i; continue; }
        float k = std::exp(-p.drag * dt);
        p.vel = { p.vel.x * k, p.vel.y * k - p.gravity * gravitySign * dt, p.vel.z * k };
        p.pos = { p.pos.x + p.vel.x * dt, p.pos.y + p.vel.y * dt, p.pos.z + p.vel.z * dt };
        ++i;
    }
    if (frozen) return;   // la neige reste suspendue
    for (int i = 0; i < flakeCount; ++i) {
        Flake& f = flakes[i];
        f.pos.y -= f.speed * gravitySign * dt;
        f.pos.x += std::sin(clock * 0.9f + f.phase) * 0.3f * dt;
        f.pos.z += std::cos(clock * 0.7f + f.phase) * 0.3f * dt;
        if (f.pos.y < snowMin.y) f.pos.y = snowMax.y;
        if (f.pos.y > snowMax.y) f.pos.y = snowMin.y;
    }
}

void Particles::draw() const
{
    for (int i = 0; i < flakeCount; ++i) {
        const Flake& f = flakes[i];
        if (shelter && f.pos.x > shelterMin.x && f.pos.x < shelterMax.x && f.pos.y > shelterMin.y && f.pos.y < shelterMax.y
            && f.pos.z > shelterMin.z && f.pos.z < shelterMax.z)
            continue;
        DrawSphereEx(f.pos, f.size / 2, 4, 6, { 235, 240, 255, 190 });   // flocon rond (peu de faces : 400 flocons)
    }
    // Normales d'abord, puis additives (lumineuses) par-dessus
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) { rlDrawRenderBatchActive(); BeginBlendMode(BLEND_ADDITIVE); }
        for (int i = 0; i < count; ++i) {
            const P& p = pool[i];
            if (p.glow != (pass == 1)) continue;
            float t = p.life / p.maxLife;   // 1 -> 0
            float s = p.size * (0.4f + 0.6f * t);
            Color c = p.color;
            c.a = (unsigned char)(c.a * std::fmin(1.f, t * 2.f));
            DrawCube(p.pos, s, s, s, c);
        }
        if (pass == 1) { rlDrawRenderBatchActive(); EndBlendMode(); }
    }
}

void Particles::clear() { count = 0; }

void Particles::setSnowShelter(Vector3 min, Vector3 max)
{
    shelter = true;
    shelterMin = min;
    shelterMax = max;
}

void Particles::setSnow(Vector3 min, Vector3 max, int n)
{
    snowMin = min;
    snowMax = max;
    shelter = false;
    flakeCount = n < (int)(sizeof(flakes) / sizeof(flakes[0])) ? n : (int)(sizeof(flakes) / sizeof(flakes[0]));
    for (int i = 0; i < flakeCount; ++i)
        flakes[i] = { { frand(min.x, max.x), frand(min.y, max.y), frand(min.z, max.z) },
                      frand(0.5f, 1.2f), frand(0.f, 6.28f), frand(0.03f, 0.06f) };
}
