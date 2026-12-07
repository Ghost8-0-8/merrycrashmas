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
  core/            contract.hpp, game.cpp : états de jeu, caméra, planificateur de glitchs (Tâche 1)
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

// Ce qu'est une entite : decide des collisions et des interactions
enum class Kind {
    Floor,      // sol et plafond : toujours solides, meme en noclip
    Wall,       // murs, etageres, etablis : traversables en noclip
    Gift,       // cadeau a ramasser (non solide)
    Chimney,    // zone de livraison (non solide)
    Reindeer,   // renne : solide, sert de plateforme
};

// pos = centre de la boite, size = dimensions completes
struct Entity {
    Vec3 pos, vel, size;
    Kind kind = Kind::Wall;
    bool solid = true;
    bool visible = true;        // false + solid = plateforme cachee (revelee par le glitch textures)
    bool used = false;          // cheminee deja livree (une seule livraison par cheminee)
    int model = 0;              // index de modele (Tache 3), 0 = cube par defaut
};

// Identifiants de sons pour playSfx()
enum Sfx { SFX_JUMP, SFX_PICKUP, SFX_DELIVER, SFX_GLITCH, SFX_CRASH, SFX_WIN, SFX_COUNT };

struct World {
    Entity player;
    std::vector<Entity> entities;   // niveau, cadeaux, cheminees, rennes
    float gravity = 20.f;           // m/s^2, positif = vers le bas (vel.y -= gravity * dt)
    float stability = 0.f;          // 0 a 1, monte quand on livre ; 1 = boss
    float timeLeft = 120.f;         // compte a rebours avant crash total
    bool noclip = false;            // glitch clipping
    bool texturesVisible = true;    // glitch textures
    bool carryingGift = false;      // le lutin porte un cadeau
    std::vector<const char*> activeGlitches;   // noms des glitchs actifs (pour le HUD)
};

// Duree et frequence des glitchs : gerees par le moteur (src/core/game.cpp)
class Glitch {
public:
    virtual ~Glitch() = default;
    virtual const char* name() const = 0;
    virtual const char* description() const { return ""; }   // ce que le joueur peut en faire (panneau des bugs)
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

1. Toutes les 20 secondes, le moteur tire un glitch de `makeGlitches()` qui n'est pas déjà actif, sans remise : chaque glitch passe une fois avant qu'un glitch ne revienne. Il reste actif 30 secondes : deux glitchs se chevauchent donc souvent. Ces durées sont des constantes en haut de `src/core/game.cpp`, gérées par le moteur et non par le glitch.
2. `start(world)` modifie l'état du monde.
3. `update(world, dt)` est appelé à chaque frame, `draw(world)` pour les effets visuels (en 3D, entre `BeginMode3D` et `EndMode3D`).
4. À la fin de sa durée, `stop(world)` annule exactement ce que `start` a fait. Le moteur tient à jour `world.activeGlitches` (noms affichables par le HUD).

Règles : un glitch ne connaît jamais les autres, ses constantes (durée, intensité) sont en haut de son fichier, et `start`/`stop` sont symétriques.

Plusieurs glitchs pouvant être actifs en même temps, un glitch applique des changements **relatifs** (`gravity = -gravity` au début, puis de nouveau à la fin) au lieu de sauvegarder puis restaurer une valeur absolue, qui écraserait l'effet d'un autre glitch.

## 3D

- Repère raylib : Y vers le haut, 1 unité = 1 mètre.
- Ordre de rendu par frame : `BeginMode3D` → niveau, lutin, `glitch->draw()` → `EndMode3D` → `bossDraw()` puis `drawHUD()` en 2D.
- Modèles : `.glb` (glTF binaire : maillage, textures et animations dans un seul fichier) dans `assets/models/`. Moins de 2 Mo et quelques milliers de triangles par modèle. Textures PNG 1024 px max dans `assets/textures/`.
- Chargement une seule fois au démarrage, avec repli : cube magenta si le modèle manque, jamais de crash.
- Animations : `LoadModelAnimations` + `UpdateModelAnimation`, dans le même `.glb` que le modèle.

## Moteur (Tâche 1)

- **États** (`src/core/game.cpp`) : Titre → Partie → Boss → Victoire, ou Défaite quand le chrono atteint 0. Entrée lance ou relance. Les glitchs sont tous arrêtés en fin de partie et à l'entrée du boss.
- **Partie** : 120 s. Chaque cadeau livré dans une cheminée ajoute 0,2 de stabilité (5 livraisons) ; à 1, le boss démarre. Une cheminée n'accepte qu'un cadeau (`Entity::used`) : son ouverture passe au vert. Après chaque livraison, un nouveau cadeau réapparaît sur la pile de départ : on ne peut jamais être bloqué faute de cadeau.
- **Guidage** : l'écran titre explique le but. En partie, une barre en bas affiche l'objectif courant et le compteur de cadeaux, des flèches jaunes montrent les cadeaux (flèches rouges et colonne de lumière vers les cheminées quand on porte un cadeau), et « [E] Ramasser / Livrer » s'affiche quand l'action est possible.
- **Collisions** : boîtes alignées sur les axes, résolues axe par axe. `Kind::Floor` (sol, plafond) et `Kind::Reindeer` sont toujours solides, `Kind::Wall` est traversable quand `world.noclip` est vrai. `Gift` et `Chimney` ne sont pas solides.
- **Gravité** : le saut part toujours à l'opposé de la gravité et sa hauteur ne dépend pas de son intensité. Quand la gravité est négative, la caméra se retourne et les commandes gauche/droite suivent.
- **Atelier** (`src/level/level.cpp`, plan en commentaire en tête de `buildWorkshop`) : pièce de 30 × 20 × 8 m, **6 cheminées, il en faut 5**, donc au moins 3 bugs à exploiter :

  | Cheminée | Où | Comment l'atteindre |
  |---|---|---|
  | C1 | au sol, coin | sans bug |
  | C2 | étagère à 3,2 m | escalier de caisses, sans bug |
  | C3 | accrochée au plafond | `GRAVITY_OVERFLOW` |
  | C4 | réserve fermée (murs de 2 m sans porte) | `COLLISION_NOT_FOUND`, ou marcher au plafond puis retomber dedans ; une caisse intérieure permet de ressortir |
  | C5 | corniche à 4,2 m | `REINDEER_OVERFLOW` : le renne se duplique en escalier jusqu'à la corniche |
  | C6 | flottante sur une plateforme cachée | `TEXTURE_NOT_FOUND` révèle les marches invisibles (en bleu) |

  Chaque cheminée est un corps `Wall` invisible (collision) et une zone `Chimney` de même taille (dessin, livraison). Une plateforme cachée est une entité `solid` et `visible = false`.
- **Panneau des bugs** (à droite, en partie) : tous les glitchs de `makeGlitches()`, leur description, ceux qui sont actifs avec le temps restant, et le délai avant le prochain. Un bandeau « ERREUR FATALE » annonce chaque nouveau bug.
- **Touches de debug** (en partie) : 1 à 9 forcent ou coupent le glitch correspondant du panneau, F1 en tire un au hasard, F2 inverse la gravité, F3 active le noclip, F4 ajoute 0,2 de stabilité.

## Glitchs livrés (`src/glitches/`)

| Touche | Nom | Effet | Fichier |
|---|---|---|---|
| 1 | `GRAVITY_OVERFLOW` | gravité inversée (relatif : `gravity = -gravity`) | `inverted_gravity.cpp` |
| 2 | `COLLISION_NOT_FOUND` | `noclip` : murs traversables, sol et plafond restent solides | `noclip.cpp` |
| 3 | `REINDEER_OVERFLOW` | chaque renne est copié 4 fois en escalier vers +x (+0,8 m par copie) ; les copies sont retirées à l'arrêt | `duplicated_reindeer.cpp` |
| 4 | `TEXTURE_NOT_FOUND` | rendu fil de fer, révèle les plateformes cachées | `missing_textures.cpp` |

Écrits par la Tâche 1 pour rendre le level design jouable : la Tâche 2 les reprend, les améliore (effets visuels dans `draw()`, sons) et en ajoute d'autres.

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
