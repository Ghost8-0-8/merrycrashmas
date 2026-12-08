#pragma once
#include "raylib.h"

// Particules 3D sans texture : poussiere, etincelles, confettis (petits cubes), neige (petites spheres).
// Tout est dessine dans BeginMode3D. Les particules suivent la gravite du monde (inversee
// avec GRAVITY_OVERFLOW) et s'arretent avec le reste quand le monde est fige (THREAD_DEADLOCK).

struct Burst {
    int count = 12;
    Color color = WHITE;
    Color color2 = BLANK;           // si alpha > 0 : couleur tiree au hasard entre color et color2
    bool rainbow = false;           // confettis : couleur vive au hasard
    Vector3 dir = { 0.f, 1.f, 0.f };
    float speed = 3.f;              // m/s
    float spread = 1.f;             // 0 = tout dans dir, 1 = toutes les directions
    float size = 0.08f;             // m
    float life = 0.6f;              // s (+/- 30 %)
    float gravity = 9.f;            // m/s^2 vers le bas du monde
    float drag = 1.5f;              // freinage par seconde
    bool glow = false;              // melange additif (etincelles, lumiere)
    float jitter = 0.f;             // rayon de la zone de depart (m)
};

class Particles {
public:
    void burst(Vector3 at, const Burst& b);
    // gravitySign : 1 normal, -1 gravite inversee. frozen : rien ne bouge.
    void update(float dt, float gravitySign, bool frozen);
    void draw() const;
    void clear();
    // Neige qui tombe dans la piece (count = 0 : pas de neige)
    void setSnow(Vector3 min, Vector3 max, int count);
    // Abri : pas de flocon dessine dans cette boite (interieur de l'atelier du village). Retire par setSnow
    void setSnowShelter(Vector3 min, Vector3 max);

private:
    struct P {
        Vector3 pos, vel;
        Color color;
        float life, maxLife, size, gravity, drag;
        bool glow;
    };
    struct Flake { Vector3 pos; float speed, phase, size; };
    P pool[2048];
    int count = 0;
    Flake flakes[400];
    int flakeCount = 0;
    Vector3 snowMin{}, snowMax{};
    bool shelter = false;
    Vector3 shelterMin{}, shelterMax{};
    float clock = 0.f;
};

Particles& particles();
