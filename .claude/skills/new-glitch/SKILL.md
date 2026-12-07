---
name: new-glitch
description: Crée un nouveau glitch pour Merry Crash Mass dans src/glitches/ en respectant le contrat Glitch (start/update/draw/stop symétriques) et l'enregistre dans makeGlitches(). À utiliser quand on demande d'ajouter, écrire ou modifier un glitch / bug du jeu (gravité inversée, clipping, rennes dupliqués, textures, etc.).
---

# Créer un glitch

Dossier de la Tâche 2 uniquement : `src/glitches/`. Ne jamais toucher `src/core/contract.hpp`.

## Fichiers

Un fichier par glitch : `src/glitches/<nom_snake>.cpp` (pas de `.hpp` nécessaire). Exposer une fabrique et l'ajouter dans `registry.cpp`.

```cpp
// src/glitches/inverted_gravity.cpp
#include "core/contract.hpp"
#include "raylib.h"

namespace {
// --- Constantes réglables (toujours en haut du fichier) ---
constexpr float kDuration = 15.f;   // secondes

class InvertedGravity : public Glitch {
public:
    const char* name() const override { return "GRAVITY_OVERFLOW"; }
    void start(World& w) override { w.gravity = -w.gravity; }
    void update(World&, float) override {}
    void draw(const World&) override {}          // appelé dans BeginMode3D
    void stop(World& w) override { w.gravity = -w.gravity; }
};
}

std::unique_ptr<Glitch> makeInvertedGravity() { return std::make_unique<InvertedGravity>(); }
```

Dans `registry.cpp` : déclarer `std::unique_ptr<Glitch> makeInvertedGravity();` puis `glitches.push_back(makeInvertedGravity());`.

Après l'ajout d'un `.cpp` : `cmake -B build` puis compiler (skill `build-run`).

## Règles

- **Symétrie** : `stop()` annule exactement ce que `start()` a fait.
- **Modifications relatives, pas de sauvegarde/restauration absolue.** Plusieurs glitchs peuvent être actifs en même temps : `gravity = -gravity` puis `-gravity` reste correct si un autre glitch a multiplié la gravité entre-temps, alors que « sauvegarder 900 puis remettre 900 » écraserait l'autre glitch. Pour un booléen partagé (`noclip`, `texturesVisible`), ne remettre que si c'est ce glitch qui l'a changé.
- **Entités ajoutées** (rennes dupliqués) : mémoriser combien on en a ajouté et retirer exactement celles-là dans `stop()` (les marquer, ne pas se fier aux index si d'autres glitchs ajoutent aussi).
- Un glitch ne connaît jamais les autres glitchs.
- Le nom (`name()`) s'affiche à l'écran : style message d'erreur, en majuscules, court (`NULL_REINDEER_EXCEPTION`).
- Effets visuels : dans `draw()`, en 3D (on est entre `BeginMode3D` et `EndMode3D`). Pas de chargement de ressource dans `draw()` ou `update()` : charger dans `start()`, libérer dans `stop()`.

## Vérification

Compiler, lancer, et si possible forcer le glitch au démarrage pour le voir tourner. Vérifier qu'après `stop()` le monde est revenu à l'état initial.
