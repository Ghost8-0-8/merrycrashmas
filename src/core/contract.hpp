#pragma once
#include <vector>
#include <memory>

// 3D, conventions raylib : Y vers le haut, 1 unite = 1 metre
struct Vec3 { float x = 0, y = 0, z = 0; };
struct Entity { Vec3 pos, vel, size; bool solid = true; bool visible = true; int model = 0; };

struct World {
    Entity player;
    std::vector<Entity> entities;   // murs, cadeaux, rennes
    float gravity = 20.f;           // m/s^2, positif = vers le bas (vel.y -= gravity * dt)
    float stability = 0.f;          // 0 a 1, monte quand on livre
    float timeLeft = 120.f;         // compte a rebours avant crash total
    bool noclip = false;            // glitch clipping
    bool texturesVisible = true;    // glitch textures
};

class Glitch {
public:
    virtual ~Glitch() = default;
    virtual const char* name() const = 0;
    virtual void start(World&) = 0;
    virtual void update(World&, float dt) = 0;
    virtual void draw(const World&) {}   // appele dans BeginMode3D / EndMode3D
    virtual void stop(World&) = 0;
};
