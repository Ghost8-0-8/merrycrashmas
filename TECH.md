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
  core/            contract.hpp, game.cpp (états, progression, caméra, panneau des bugs), menu.cpp, settings.cpp (Tâche 1)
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
    Floor,      // indestructible (sol, plafond, baies serveur) : toujours solide, meme en noclip
    Wall,       // murs, etageres, etablis : traversables en noclip
    Gift,       // cadeau a ramasser (non solide)
    Chimney,    // zone de livraison (non solide)
    Reindeer,   // renne : solide, sert de plateforme ; vel = direction de son escalier (REINDEER_OVERFLOW)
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
    float stability = 0.f;          // 0 a 1 : progression sur l'ensemble des niveaux ; 1 = boss
    float timeLeft = 120.f;         // compte a rebours du niveau avant crash
    bool noclip = false;            // glitch clipping
    bool texturesVisible = true;    // glitch textures
    bool carryingGift = false;      // le lutin porte un cadeau
    std::vector<const char*> activeGlitches;   // noms des glitchs actifs (pour le HUD)
};

// Les glitchs sont actives et coupes par le joueur (touches 1-4), une fois debloques par les niveaux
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
| Paramètres | `src/core/settings.hpp` | `Settings& settings();` : `musicVolume` et `sfxVolume` (0 à 1) sont à appliquer par l'UI à ses sons ; le volume général est appliqué par le moteur |
| Boss | `src/boss/boss.hpp` | `void bossStart(World&); void bossUpdate(World&, float dt); void bossDraw(const World&); bool bossDone();` |

La Tâche 1 appelle tout depuis `main.cpp`. Chaque module livre un stub vide dès la première heure pour que le projet compile en permanence.

## Cycle de vie d'un glitch

1. Le niveau `i` donne accès aux `i` premiers glitchs de `makeGlitches()` (l'ordre du registre est donc l'ordre de déblocage).
2. Le joueur appuie sur la touche du glitch : le moteur appelle `start(world)`. Il appuie de nouveau : `stop(world)`.
3. Tant qu'il est actif, `update(world, dt)` est appelé à chaque frame et `draw(world)` pour les effets visuels (en 3D, entre `BeginMode3D` et `EndMode3D`).
4. En fin de niveau (réussi ou chrono écoulé), le moteur arrête tous les glitchs actifs. Le moteur tient à jour `world.activeGlitches` (noms affichables par le HUD).

Règles : un glitch ne connaît jamais les autres, ses constantes (durée, intensité) sont en haut de son fichier, et `start`/`stop` sont symétriques. `description()` dit en quelques mots ce que le joueur peut en faire : elle s'affiche dans le panneau et sur l'écran de déblocage.

Plusieurs glitchs pouvant être actifs en même temps, un glitch applique des changements **relatifs** (`gravity = -gravity` au début, puis de nouveau à la fin) au lieu de sauvegarder puis restaurer une valeur absolue, qui écraserait l'effet d'un autre glitch.

## 3D

- Repère raylib : Y vers le haut, 1 unité = 1 mètre.
- Ordre de rendu par frame : `BeginMode3D` → niveau, lutin, `glitch->draw()` → `EndMode3D` → `bossDraw()` puis `drawHUD()` en 2D.
- Modèles : `.glb` (glTF binaire : maillage, textures et animations dans un seul fichier) dans `assets/models/`. Moins de 2 Mo et quelques milliers de triangles par modèle. Textures PNG 1024 px max dans `assets/textures/`.
- Chargement une seule fois au démarrage, avec repli : cube magenta si le modèle manque, jamais de crash.
- Animations : `LoadModelAnimations` + `UpdateModelAnimation`, dans le même `.glb` que le modèle.

## Moteur (Tâche 1)

- **États** (`src/core/game.cpp`) : Menu principal → Niveau ⇄ Pause → Niveau terminé (écran bleu qui annonce le bug débloqué) → niveau suivant… → Boss → Victoire. Chrono écoulé : Défaite (réessayer ou menu). Sous-menus Paramètres, Comment jouer et Choisir un niveau, accessibles depuis le menu principal ou la pause ; on revient à l'écran d'origine.
- **Menus** (`src/core/menu.cpp`) : widget générique, boutons, curseurs et cases, au clavier (flèches / ZQSD, Entrée, Échap) et à la souris (survol, clic, glisser un curseur). En jeu la souris est capturée, elle est libérée dans les menus. Échap ne quitte plus le jeu (`SetExitKey(KEY_NULL)`), il ouvre la pause ; tout est figé pendant la pause.
- **Paramètres** (`src/core/settings.cpp`) : sauvegardés dans `settings.cfg` (une ligne `clé valeur`, ignoré par git) dans le dossier de lancement, à la sortie du menu Paramètres, à chaque niveau atteint et en quittant. Contient aussi `maxLevelReached` (Continuer, niveaux ouverts dans Choisir un niveau).
- **Niveau** : livrer un cadeau dans chaque cheminée (`Entity::used`, ouverture verte une fois livrée). Un nouveau cadeau réapparaît sur la pile après chaque livraison. `world.stability` = progression sur l'ensemble des niveaux.
- **Chutes** : sortir du niveau (trou dans le sol, trou dans le plafond en gravité inversée, sortie par les murs extérieurs en noclip) ramène au départ ; le cadeau porté retourne sur la pile. Bandeau « SEGMENTATION FAULT ».
- **Guidage** : écran titre, bandeau de titre et de consigne au début de chaque niveau, barre d'objectif en bas (objectif, niveau, cheminées), flèches jaunes vers les cadeaux, flèches rouges et colonnes de lumière vers les cheminées à livrer, invite « [E] Ramasser / Livrer ».
- **Panneau des bugs** (à droite) : bugs débloqués avec leur touche, leur description et leur état ON/OFF ; les autres sont « Verrouillé ».
- **Collisions** : boîtes alignées sur les axes, résolues axe par axe. `Kind::Floor` (sol, plafond, baies serveur : indestructible, gris violacé) et `Kind::Reindeer` sont toujours solides, `Kind::Wall` est traversable quand `world.noclip` est vrai. `Gift` et `Chimney` ne sont pas solides.
- **Saut et déplacement** (`src/player/player.cpp`, réglages en haut du fichier) : légère inertie (vitesse max en 0,1 s, contrôle un peu réduit en l'air) ; saut de 1,4 m Espace maintenu, environ 1 m sur un simple appui (gravité doublée en montée après 0,1 s si Espace est relâché) ; coyote time de 0,1 s après avoir quitté un bord ; un appui sur Espace jusqu'à 0,12 s avant l'atterrissage est mémorisé.
- **Ombre** : disque sombre sous le lutin, projeté dans le sens de la gravité sur la surface où il retomberait (au plafond en gravité inversée), plus petit et plus pâle avec la distance. Pas d'ombre au-dessus du vide ; les plateformes cachées n'en reçoivent pas tant que les textures sont là (sinon le chemin serait dévoilé), en fil de fer l'ombre devient un cercle.
- **Lutin coincé** (`Game::toggleGlitch`) : couper un bug qui laisserait le lutin dans un solide (clipping coupé au milieu d'un mur) est refusé, bandeau « ACCESS DENIED ». Un bug qui fait apparaître un solide sur le lutin (copie de renne) le pose dessus ou à côté par le plus court chemin (`unstickPlayer`, 1,2 m max) ; sans place libre, le bug ne s'active pas (« OUT OF MEMORY »). Vaut pour tous les glitchs, sans connaître leur nom.
- **Gravité** : le saut part toujours à l'opposé de la gravité. Quand la gravité est négative, la caméra se retourne et les commandes gauche/droite suivent.
- **Touches** : R recommence le niveau, F11 bascule le plein écran (fenêtre sans bordure). Debug : F5 termine le niveau, F6 rend tous les bugs disponibles.

## Niveaux (`src/level/level.cpp`)

Chaque niveau est une fonction `levelN()` qui pose ses boîtes avec `add(kind, x0, x1, y0, y1, z0, z1)` (bornes), plus des aides : `floorRect`, `ceilingRect` (avec ou sans trou), `shell` (murs extérieurs), `chimney`, `reindeer` (avec la direction de son escalier), plateformes invisibles (`visible = false`). Les réglages (nom, consigne, chrono, nombre de bugs, hauteur) sont dans `kLevels`.

| Niveau | Chrono | Bugs | Cheminées et ce qu'elles demandent |
|---|---|---|---|
| 0 Premier jour au service colis | 60 s | aucun | au sol ; sur un bloc par un escalier de caisses |
| 1 Le premier plantage | 75 s | gravité | au plafond ; derrière un mur de 5,8 m (passer par le plafond) ; sur un pilier de 5 m (couper la gravité au-dessus) |
| 2 Fuite de mémoire | 90 s | + clipping | réserve fermée (clipping) ; salle suspendue à 4 m (gravité + clipping) ; coin fermé par des baies serveur indestructibles surmontées de murs (gravité + clipping) |
| 3 Rennes en double | 110 s | + rennes | gouffre de 6 m sans plafond, deux rennes font le pont aller et retour ; cheminée de l'autre rive ; pilier (rennes + gravité) ; réserve (rennes + clipping) |
| 4 Écran noir | 150 s | + textures | gouffre géant : chemin invisible au sol jusqu'à l'autre rive (textures) ; cheminée suspendue au bout d'un chemin invisible au plafond (gravité + textures) ; réserve (textures + clipping) ; corniche (textures + rennes) |

Toutes ces solutions sont vérifiées par un scénario automatique : chaque cheminée est atteinte avec ses bugs, et bloquée sans eux.

## Glitchs livrés (`src/glitches/`)

| Touche | Nom | Effet | Fichier |
|---|---|---|---|
| 1 | `GRAVITY_OVERFLOW` | gravité inversée (relatif : `gravity = -gravity`) | `inverted_gravity.cpp` |
| 2 | `COLLISION_NOT_FOUND` | `noclip` : murs traversables, sol et plafond restent solides | `noclip.cpp` |
| 3 | `REINDEER_OVERFLOW` | chaque renne est copié 4 fois en escalier dans la direction de son `vel` (+0,8 m par copie) ; les copies sont retirées à l'arrêt | `duplicated_reindeer.cpp` |
| 4 | `TEXTURE_NOT_FOUND` | rendu fil de fer, révèle les plateformes cachées | `missing_textures.cpp` |

L'ordre du registre est l'ordre de déblocage (niveau 1 → touche 1, etc.). Écrits par la Tâche 1 pour rendre le level design jouable : la Tâche 2 les reprend, les améliore (effets visuels dans `draw()`, sons) et en ajoute d'autres.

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
