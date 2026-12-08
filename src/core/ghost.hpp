#pragma once
#include "core/contract.hpp"
#include <vector>

// Fantome du record : la trajectoire du lutin pendant la meilleure partie d'un niveau, rejouee en meme
// temps que le joueur (course contre son record). Echantillons a kGhostRate Hz sur l'horloge du chrono
// du niveau (Game::playTime). Sauvegarde : un fichier ghost<N>.dat par niveau, a cote de settings.cfg.

constexpr int kGhostRate = 30;              // echantillons par seconde de chrono
constexpr float kGhostMaxSeconds = 600.f;   // 10 min enregistrees au plus : au-dela, le fantome s'arrete la
constexpr float kGhostFadeOut = 1.2f;       // s : a la fin de sa trajectoire, le fantome s'efface

// Drapeaux d'un echantillon
constexpr unsigned char kGhostInverted = 1;   // gravite inversee : lutin a l'envers
constexpr unsigned char kGhostAirborne = 2;   // en l'air (pose de saut)
constexpr unsigned char kGhostRunning = 4;    // court (animation de course)

// Etat du lutin a un instant
struct GhostFrame {
    Vec3 pos;                   // centre du lutin
    float facing = 0.f;         // direction (radians, comme playerFacing)
    float height = 1.2f;        // taille (m) : SCALE_NOT_FOUND la change
    unsigned char flags = 0;    // kGhostInverted | kGhostAirborne | kGhostRunning
};

// Une partie enregistree
struct GhostRun {
    float time = 0.f;                 // chrono a l'arrivee (s) : le record
    std::vector<GhostFrame> frames;   // frames[i] : instant i / kGhostRate
    bool empty() const { return frames.size() < 2; }
    float duration() const { return frames.empty() ? 0.f : (float)(frames.size() - 1) / kGhostRate; }
};

// Fantome a l'instant t : position interpolee (sans glisser a travers une teleportation : plantage,
// monde qui boucle, retour en arriere). fade : 1 pendant la trajectoire, puis 0 en kGhostFadeOut s.
// vy : vitesse vers le haut du lutin (m/s), pour la pose de saut.
struct GhostSample {
    GhostFrame frame;
    float fade = 0.f;
    float vy = 0.f;
};
GhostSample ghostAt(const GhostRun& run, float t);

// Enregistrement de la partie en cours
class GhostRecorder {
public:
    void reset() { run.frames.clear(); }
    // A chaque pas de physique : garde un echantillon par 1 / kGhostRate s de chrono
    void record(float playTime, const GhostFrame& f);
    // Partie terminee en time secondes
    GhostRun finish(float time) const;

private:
    GhostRun run;
};

// Fantome du record du niveau : celui de la session, sinon ghost<N>.dat (lu une seule fois, garde s'il va
// avec le record de settings.cfg) ; nullptr si aucun
const GhostRun* bestGhost(int level);
// Debut de niveau : oublie le fantome s'il ne part pas de start (depart du lutin) : enregistre sur une
// ancienne version du niveau, il courrait ailleurs
void dropStaleGhost(int level, Vec3 start);
// Nouveau record de la session : devient le fantome du niveau, en memoire seulement (comme le mode jury)
void keepGhost(int level, const GhostRun& run);
// Ecrit ghost<N>.dat ; rien en mode capture (settings.cfg en lecture seule). false si rien n'est ecrit
bool saveGhost(int level, const GhostRun& run);
// Fichier explicite (outil de capture, banc de test). loadGhostFile : false si absent ou abime, out intact
bool saveGhostFile(const char* path, int level, const GhostRun& run);
bool loadGhostFile(const char* path, int level, GhostRun& out);
