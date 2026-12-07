#pragma once
#include <vector>
#include <memory>

// 3D, conventions raylib : Y vers le haut, 1 unite = 1 metre
struct Vec3 { float x = 0, y = 0, z = 0; };

// Ce qu'est une entite : decide des collisions et des interactions
enum class Kind {
    Floor,      // indestructible (sol, plafond, baies serveur) : toujours solide, meme en noclip
    Wall,       // murs, etageres, etablis : traversables en noclip
    Gift,       // cadeau a ramasser (non solide)
    Chimney,    // zone de livraison (non solide)
    Reindeer,   // renne : solide, sert de plateforme ; vel = direction de son escalier (REINDEER_OVERFLOW)
    Hazard,     // piege (presse, laser) : non solide, le toucher ramene au depart
};

// pos = centre de la boite, size = dimensions completes
struct Entity {
    Vec3 pos, vel, size;
    Kind kind = Kind::Wall;
    bool solid = true;
    bool visible = true;        // false + solid = plateforme cachee (revelee par le glitch textures)
    bool used = false;          // cheminee deja livree (une seule livraison par cheminee)
    int model = 0;              // index de modele (Tache 3), 0 = cube par defaut
    // Mouvement de va-et-vient (plateformes, presses) : actif si period > 0.
    // pos = origin + travel * (1 - cos(2 pi (t / period + phase))) / 2 ; fige si World::frozen.
    Vec3 origin, travel;
    float period = 0.f, phase = 0.f;
};

// Identifiants de sons pour playSfx()
enum Sfx { SFX_JUMP, SFX_PICKUP, SFX_DELIVER, SFX_GLITCH, SFX_CRASH, SFX_WIN, SFX_COUNT };

struct World {
    Entity player;
    std::vector<Entity> entities;   // niveau, cadeaux, cheminees, rennes
    float gravity = 20.f;           // m/s^2, positif = vers le bas (vel.y -= gravity * dt)
    float stability = 0.f;          // 0 a 1 : progression sur l'ensemble des niveaux ; 1 = boss
    float timeLeft = 120.f;         // compte a rebours du niveau avant crash
    bool noclip = false;            // glitch clipping
    bool texturesVisible = true;    // glitch textures
    bool frozen = false;            // glitch deadlock : tout ce qui bouge s'arrete
    bool carryingGift = false;      // le lutin porte un cadeau
    Vec3 boundsMin, boundsMax;      // limites interieures du niveau (glitch monde qui boucle)
    std::vector<const char*> activeGlitches;   // noms des glitchs actifs (pour le HUD)
};

// Les glitchs sont actives et coupes par le joueur (touches 1-8), une fois debloques par les niveaux.
// Le moteur recree les glitchs au debut de chaque niveau (etat interne remis a zero).
class Glitch {
public:
    virtual ~Glitch() = default;
    virtual const char* name() const = 0;
    virtual const char* description() const { return ""; }   // ce que le joueur peut en faire (panneau des bugs)
    virtual void start(World&) = 0;
    virtual void update(World&, float dt) = 0;
    virtual void draw(const World&) {}   // appele dans BeginMode3D / EndMode3D
    virtual void stop(World&) = 0;
    // Glitch instantane (ex. retour en arriere) : le moteur appelle start puis stop aussitot.
    virtual bool instant() const { return false; }
    // Appele a chaque frame des que le glitch est debloque, actif ou non (ex. enregistrer un historique).
    virtual void tick(const World&, float) {}
};
