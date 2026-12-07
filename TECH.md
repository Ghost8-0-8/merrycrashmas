# Documentation technique

## Stack

- C++17
- raylib 5.5, en 3D (récupéré par CMake via FetchContent, aucune installation manuelle)
- CMake 3.16 ou plus
- Cibles : Linux (x2), Windows (x1)

Aucune autre dépendance.

## Build

Linux :

```
cmake -B build
cmake --build build -j
./build/merry_crash_mass
```

Windows (Visual Studio ou MinGW) :

```
cmake -B build
cmake --build build --config Release
```

Le premier `cmake -B build` télécharge et compile raylib 5.5 (environ 1 minute, connexion internet requise une seule fois).

Paquets système requis sous Linux (fenêtre X11, OpenGL, audio) :

```
# Fedora
sudo dnf install gcc-c++ cmake git libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel mesa-libGL-devel alsa-lib-devel
# Ubuntu / Debian
sudo apt install build-essential cmake git libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev libasound2-dev
```

Windows : rien à installer en dehors de Visual Studio (charge de travail C++) ou MinGW, plus CMake et git. L'exe est lié statiquement (pas de DLL ni de redistribuable à fournir) et n'ouvre pas de console en Release. Avec Visual Studio, `build/merry_crash_mass.sln` lance le jeu depuis la racine du repo (F5).

Distribution : à chaque build, `assets/` est copié à côté de l'exe. Le dossier de l'exe se zippe tel quel ; s'il ne trouve pas `assets/` dans le répertoire courant, le jeu se place dans le dossier de l'exe.

Le `CMakeLists.txt` utilise `file(GLOB_RECURSE SRC src/*.cpp)` : ajouter un `.cpp` ne demande jamais de toucher au CMake. Relancer `cmake -B build` après l'ajout d'un fichier.

Le jeu se lance depuis la racine du repo, les assets sont lus avec des chemins relatifs `assets/...`.

## Arborescence

```
CMakeLists.txt
assets/            modèles .glb, textures, sons, police (Tâche 3)
src/
  main.cpp         boucle principale (Tâche 1)
  core/            contract.hpp, World, états de jeu (Tâche 1)
  player/          lutin, mouvement, collisions (Tâche 1)
  level/           niveau de l'atelier (Tâche 1)
  glitches/        un fichier par glitch, registry (Tâche 2)
  ui/              HUD, assets, sons (Tâche 3)
  boss/            écran bleu final (Tâche 3)
```

## Contrat commun

Fichier `src/core/contract.hpp`, propriété de la Tâche 1, figé après la première heure.

```cpp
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
```

## Interfaces entre modules

| Module | Fichier | Fonctions |
|---|---|---|
| Glitchs | `src/glitches/registry.hpp` | `std::vector<std::unique_ptr<Glitch>> makeGlitches();` |
| UI | `src/ui/ui.hpp` | `bool loadAssets(); void unloadAssets(); void drawHUD(const World&); void playSfx(int id);` |
| Boss | `src/boss/boss.hpp` | `void bossStart(World&); void bossUpdate(World&, float dt); void bossDraw(const World&); bool bossDone();` |

La Tâche 1 appelle tout depuis `main.cpp`. Chaque module livre un stub vide dès la première heure pour que le projet compile en permanence.

## Cycle de vie d'un glitch

1. Toutes les 20 secondes, le moteur prend un glitch dans `makeGlitches()`.
2. `start(world)` modifie l'état du monde.
3. `update(world, dt)` est appelé à chaque frame, `draw(world)` pour les effets visuels (en 3D, entre `BeginMode3D` et `EndMode3D`).
4. À la fin de sa durée, `stop(world)` restaure exactement l'état d'origine.

Règles : un glitch ne connaît jamais les autres, ses constantes (durée, intensité) sont en haut de son fichier, et `start`/`stop` sont symétriques.

Plusieurs glitchs pouvant être actifs en même temps, un glitch applique des changements **relatifs** (`gravity = -gravity` au début, puis de nouveau à la fin) au lieu de sauvegarder puis restaurer une valeur absolue, qui écraserait l'effet d'un autre glitch.

## 3D

- Repère raylib : Y vers le haut, 1 unité = 1 mètre.
- Ordre de rendu par frame : `BeginMode3D` → niveau, entités, `glitch->draw()`, `bossDraw()` → `EndMode3D` → `drawHUD()` en 2D.
- Modèles : `.glb` (glTF binaire : maillage, textures et animations dans un seul fichier) dans `assets/models/`. Moins de 2 Mo et quelques milliers de triangles par modèle. Textures PNG 1024 px max dans `assets/textures/`.
- Chargement une seule fois au démarrage, avec repli : cube magenta si le modèle manque, jamais de crash.
- Animations : `LoadModelAnimations` + `UpdateModelAnimation`, dans le même `.glb` que le modèle.

## Conventions

- Branches : `moteur`, `glitchs`, `ui`, fusion sur `main` quand ça compile.
- Commits : `[ADD] changement effectué`, très bref.
- Ne jamais modifier les dossiers d'une autre tâche, demander à la personne concernée.
- Assets : légers (quelques Mo maximum), texture de repli magenta si un fichier manque, jamais de crash.
- Garder en permanence un jeu qui compile et se lance. Si ça ne compile pas, on répare avant d'ajouter.

## Claude Code

Le repo contient une configuration partagée pour Claude Code :

- `CLAUDE.md` : règles d'équipe (dossiers par tâche, contrat figé, toujours compilable) et conventions 3D. Claude le lit à chaque session.
- `.claude/settings.json` : active le plugin `clangd-lsp` (diagnostics C++ en direct pour Claude) et autorise sans confirmation `cmake`, le lancement du jeu et `git status/diff/log`. À l'ouverture du repo, Claude Code propose d'installer le plugin : accepter.
  - clangd doit être installé : `sudo dnf install clang-tools-extra` (Fedora), `sudo apt install clangd` (Ubuntu), `winget install LLVM.LLVM` (Windows). Il lit `build/compile_commands.json`, généré par `cmake -B build`.
- `.claude/skills/` : skills du projet, utilisés automatiquement par Claude ou appelés par leur nom.
  - `build-run` : compiler, lancer, lire les logs.
  - `new-glitch` : créer un glitch conforme au contrat (Tâche 2).
  - `asset-3d` : générer un modèle avec Meshy et l'intégrer dans raylib (Tâche 3).
- Plugin **Meshy** (génération de modèles 3D, rig, animation) : à ajouter sur son compte depuis l'annuaire de plugins Claude (rechercher « Meshy »), il demande un compte Meshy. Utile surtout pour la Tâche 3.
- Skills intégrés utiles : `/code-review` avant une fusion sur `main`, `run` pour lancer le jeu et prendre des captures, `/simplify` pour le polish.
