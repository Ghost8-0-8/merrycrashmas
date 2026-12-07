#pragma once
#include <vector>
#include <memory>

struct Vec2 { float x = 0, y = 0; };
struct Entity { Vec2 pos, vel, size; bool solid = true; bool visible = true; int sprite = 0; };

struct World {
    Entity player;
    std::vector<Entity> entities;   // murs, cadeaux, rennes
    float gravity = 900.f;          // positif = vers le bas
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
    virtual void draw(const World&) {}
    virtual void stop(World&) = 0;
};
