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
tests/             banc de test des niveaux, sans fenêtre (Tâche 1)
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

- **États** (`src/core/game.cpp`) : Menu principal → Niveau ⇄ Pause → Niveau terminé (écran bleu qui annonce le bug débloqué) → niveau suivant… → Boss → Victoire. Chrono écoulé : Défaite (réessayer ou menu). Sous-menus Paramètres, Comment jouer et Choisir un niveau, accessibles depuis le menu principal ou la pause ; on revient à l'écran d'origine. Crédits depuis le menu principal et l'écran de victoire (`kAuthors` en haut de game.cpp) : noms qui apparaissent en cascade, clic sur un nom = son GitHub (`OpenURL`).
- **Menus** (`src/core/menu.cpp`) : widget générique, boutons, curseurs et cases, au clavier (flèches / ZQSD, Entrée, Échap) et à la souris (survol, clic, glisser un curseur). En jeu la souris est capturée, elle est libérée dans les menus. Échap ne quitte plus le jeu (`SetExitKey(KEY_NULL)`), il ouvre la pause ; tout est figé pendant la pause.
- **Paramètres** (`src/core/settings.cpp`) : sauvegardés dans `settings.cfg` (une ligne `clé valeur`, ignoré par git) dans le dossier de lancement, à la sortie du menu Paramètres, à chaque niveau atteint et en quittant. Contient aussi `maxLevelReached` (Continuer, niveaux ouverts dans Choisir un niveau).
- **Niveau** : livrer un cadeau dans chaque cheminée (`Entity::used`, ouverture verte une fois livrée). Un nouveau cadeau réapparaît sur la pile après chaque livraison. `world.stability` = progression sur l'ensemble des niveaux.
- **Chutes** : sortir du niveau (trou dans le sol, trou dans le plafond en gravité inversée, sortie par les murs extérieurs en noclip) ramène au départ ; le cadeau porté retourne sur la pile. Bandeau « SEGMENTATION FAULT ».
- **Pièges** (`Kind::Hazard`, rouges et pulsants) : non solides, les toucher ramène au départ. Bandeau « KERNEL PANIC ».
- **Objets mobiles** (`mover()` dans level.cpp) : va-et-vient en cosinus (`origin`, `travel`, `period`, `phase`), mis à jour par `updateMovers()` avant le lutin. Une plateforme solide emporte le lutin posé dessus et sort celui qu'elle percute par l'axe le plus court (dessus si elle monte sous lui). Jamais dans un autre solide : sinon `unstickPlayer()`, et sans place libre il est écrasé (retour au départ, « KERNEL PANIC »). Tout s'arrête quand `world.frozen` est vrai.
- **Taille du lutin** : la vitesse suit `sqrt(taille)` et le saut suit la taille. La caméra se rapproche quand il rapetisse. Le lutin franchit seul une marche de moins de 0,3 m (à sa taille), utile pour monter sur une plateforme mobile.
- **Lutin coincé** (`Game::toggleGlitch`, `unstickPlayer()`) : couper un bug qui laisserait le lutin dans un solide (clipping coupé dans un mur, retour à la taille normale sous un conduit) est refusé, bandeau « ACCESS DENIED » : il faut d'abord se dégager. Quand un solide apparaît sur le lutin (copie de renne) ou que le lutin est déplacé dans un solide (retour en arrière, monde qui boucle), `unstickPlayer()` le sort par la face la plus proche (1,2 m max, on préfère remonter dessus), sinon cherche la position libre la plus proche (3 m max) ; à l'activation d'un bug, sans place libre, le bug ne s'active pas (« OUT OF MEMORY »). Vaut pour tous les glitchs, sans connaître leur nom.
- **Guidage** : écran titre, bandeau de titre et de consigne au début de chaque niveau, barre d'objectif en bas (objectif, niveau, cheminées), invite « [E] Ramasser / Livrer ». Objectifs du moment (cadeaux mains vides, cheminées cadeau en main) : flèches 3D qui flottent avec un halo (la plus proche plus grosse), anneaux qui s'élargissent, colonne de lumière dégradée au-dessus des cheminées. Trois chevrons au sol autour du lutin pointent vers l'objectif le plus proche. Hors champ : pastille au bord de l'écran (icône cadeau ou cheminée, pointe vers la cible, distance en mètres) ; toutes les cheminées restantes, ou le cadeau le plus proche.
- **Panneau des bugs** (à droite) : bugs débloqués avec leur touche, leur description et leur état ON/OFF ; les autres sont « Verrouillé ». En dessous, la jauge de surchauffe.
- **Surchauffe** (`Game::updateHeat`, réglages en haut de game.cpp) : `heat` monte de 8 %/s par bug actif au-delà du premier (2 bugs : 12,5 s, 3 bugs : 6 s), redescend de 5 %/s avec un seul bug et de 20 %/s sans bug. Les bugs instantanés ne comptent pas. À 100 % : tous les bugs coupés, retour au départ, bandeau « CPU OVERHEAT ». Remise à zéro à chaque début de niveau.
- **Collisions** : boîtes alignées sur les axes, résolues axe par axe, en sous-pas de 1/120 s max (pas de traversée des dalles fines après un à-coup). Un solide dans lequel le lutin était déjà avant le pas (poussé, téléporté) est ignoré : il en sort en marchant au lieu d'être téléporté de l'autre côté. Après une téléportation (départ, retour au départ, retour en arrière), `resetPlayerMotion()` oublie l'état du saut. `Kind::Floor` (sol, plafond, baies serveur : indestructible, gris violacé) et `Kind::Reindeer` sont toujours solides, `Kind::Wall` est traversable quand `world.noclip` est vrai. `Gift` et `Chimney` ne sont pas solides.
- **Saut et déplacement** (`src/player/player.cpp`, réglages en haut du fichier) : légère inertie (vitesse max en 0,1 s, contrôle un peu réduit en l'air) ; saut de 1,4 m Espace maintenu (à taille normale), environ 1 m sur un simple appui (gravité doublée en montée après 0,1 s si Espace est relâché) ; coyote time de 0,1 s après avoir quitté un bord ; un appui sur Espace jusqu'à 0,12 s avant l'atterrissage est mémorisé. Les commandes arrivent par `PlayerInput` (lu une fois par image), `updatePlayer()` renvoie les événements du pas (`PlayerEvents` : saut, atterrissage, pas, cadeau ramassé, livraison). Sprite écrasé à l'atterrissage et étiré au saut.
- **Ombre** : disque sombre sous le lutin, projeté dans le sens de la gravité sur la surface où il retomberait (au plafond en gravité inversée), plus petit et plus pâle avec la distance. Pas d'ombre au-dessus du vide ; les plateformes cachées n'en reçoivent pas tant que les textures sont là (sinon le chemin serait dévoilé), en fil de fer l'ombre devient un cercle.
- **Retours visuels** (`Game::feedback`, réglages en haut de game.cpp) : secousse de caméra (`shake`, amplitude en shake², multipliée par le réglage « Secousses »), flash plein écran et parasites, qui décroissent seuls. Activer un bug : flash de sa couleur (une par bug) ; le couper : plus léger ; plantage (chute, piège, bug refusé, bandeau court) : flash rouge et parasites ; surchauffe : le plus fort. La gravité qui s'inverse élargit le champ de vision un instant. Au-delà de 50 % de surchauffe, l'écran se brouille de plus en plus ; il grésille aussi sous 10 s de chrono et pendant le crash de fin de niveau. Les parasites passent par une `RenderTexture` (bandes décalées, couleurs séparées, lignes de balayage), seulement quand il y en a : sinon rendu direct avec MSAA. Motifs changés 10 fois par seconde au plus.
- **Effets** (`src/core/particles.cpp`, `Game::playerFx`) : particules en petits cubes (poussière aux pas, au saut et à l'atterrissage, étincelles au ramassage, confettis à la livraison et en fin de niveau, éclats rouges sur un piège, nuage de pixels au déclenchement d'un bug), neige dans chaque pièce. Elles suivent la gravité du monde et se figent avec THREAD_DEADLOCK. Caméra : secousses (atterrissage lourd, piège, bug, livraison), hauteur lissée pendant les sauts. Écran : flash doré à la livraison, texte « Livré ! » qui monte.
- **Effets par bug** : la caméra roule pendant le retournement de gravité, le lutin grésille en cyan en noclip, la taille du sprite suit la miniaturisation en douceur (la collision change aussitôt), l'écran se teinte de bleu avec un vignettage et les pièges figés tremblent en deadlock, éclats aux bords de sortie et d'arrivée quand le monde boucle, retour en arrière : aperçu permanent (hologramme du lutin dans un faisceau à l'arrivée, cadran au sol dont l'aiguille tourne à l'envers, deux échos pâles sur le chemin, traînée lumineuse au sol parcourue d'étincelles qui remontent vers le passé, masqué si l'arrivée est à moins de 0,6 m) ; au déclenchement, traînée de particules bleues, vue qui se resserre puis revient et effet cassette rembobinée 0,55 s (teinte bleue, bandes de bruit, « ◀◀ REWIND »). `drawPlayerGhost()` dessine la silhouette du lutin en additif (le shader des sprites jette les pixels à moins de 50 % d'opacité : l'alpha dose la luminosité).
- **Physique à pas fixe** (`Game::updatePlaying`) : la physique avance par pas de 1/120 s, quel que soit le nombre d'images par seconde (même hauteur de saut à 30 ou 240 FPS). Les commandes sont lues une fois par image (`readPlayerInput`), un appui n'est consommé que par un seul pas. À l'affichage, le lutin et les objets mobiles sont interpolés entre les deux derniers pas (sauf téléportation).
- **Caméra** : se rapproche vite quand un mur passe devant puis recule doucement, recule un peu pendant les grandes chutes (pas d'anticipation dans la direction de course : elle donnait mal à la tête).
- **Aides de plateforme** : si la tête accroche de moins de 22 cm le bord d'un obstacle pendant un saut, le lutin glisse à côté ; s'il rate un rebord de moins de 30 cm (au sol ou en l'air), il se hisse dessus. Le cadeau porté balance avec un peu d'inertie.
- **Panneau des bugs et menus** : la ligne d'un bug s'illumine quand on l'active ou le coupe ; le bug du niveau clignote avec l'étiquette NOUVEAU jusqu'au premier essai (6 s maximum). Menus : fondu et glissement à l'ouverture, cadre de sélection qui glisse et grossit. Le lutin se tourne en douceur et ne change de sprite de direction qu'avec une marge (pas de clignotement en diagonale) ; la course s'anime à la vitesse réelle.
- **Paramètres d'effets** : « Secousses » (0 à 100 %) et « Flashs et clignotements » (flashs, parasites à l'écran, grésillement), sauvegardés dans `settings.cfg` (`shakeIntensity`, `screenFlashes`).
- **Rythme** : micro-pause de 70 ms à chaque livraison, crash animé de 1,1 s au ralenti avant l'écran bleu de fin de niveau, lutin qui se matérialise au départ et après une chute, cadeaux qui flottent, cheminées livrées qui fument, chrono géant qui pulse et écran qui grésille sous 10 s.
- **Gravité** : le saut (1,4 m) part toujours à l'opposé de la gravité. Quand la gravité est négative, la caméra se retourne et les commandes gauche/droite suivent.
- **Touches** : R recommence le niveau, F11 bascule le plein écran (fenêtre sans bordure). Debug : F5 termine le niveau, F6 rend tous les bugs disponibles. Mode jury (F9, pour la soutenance) : tous les niveaux s'ouvrent dans le menu pour la session, sans toucher la sauvegarde, avec un rappel en bas à droite. Les bugs se pilotent avec 1 à 9.

## Niveaux (`src/level/level.cpp`)

Chaque niveau est une fonction `levelN()` (tutoriel) ou `storyN()` (mode histoire) qui pose ses boîtes avec `add(kind, x0, x1, y0, y1, z0, z1)` (bornes), plus des aides : `floorRect`, `ceilingRect`, `slab` (dalle indestructible percée de trous rectangulaires : sol, plafond, grille), `shell` (murs extérieurs, déclare aussi les limites de la pièce), `setRoom` (limites sans murs), `chimney`, `reindeer` (avec la direction de son escalier), `mover` (objet mobile), plateformes invisibles (`visible = false`). Les limites de la pièce (`world.boundsMin/Max`, du sol au plafond) servent au monde qui boucle. Les réglages (nom, consigne, chrono, nombre de bugs, hauteur) sont dans `kLevels`.

| Niveau | Chrono | Bugs | Cheminées et ce qu'elles demandent |
|---|---|---|---|
| 0 Premier jour au service colis | 60 s | aucun | au sol ; sur un bloc par un escalier de caisses |
| 1 Le premier plantage | 75 s | gravité | au plafond ; derrière un mur de 5,8 m (passer par le plafond) ; sur un pilier de 5 m (couper la gravité au-dessus) |
| 2 Fuite de mémoire | 90 s | + clipping | réserve fermée (clipping) ; salle suspendue à 4 m (gravité + clipping) ; coin fermé par des baies serveur indestructibles surmontées de murs (gravité + clipping) |
| 3 Rennes en double | 110 s | + rennes | gouffre de 6 m sans plafond, deux rennes font le pont aller et retour ; cheminée de l'autre rive ; pilier (rennes + gravité) ; réserve (rennes + clipping) |
| 4 Écran noir | 150 s | + textures | gouffre géant : chemin invisible au sol jusqu'à l'autre rive (textures) ; cheminée suspendue au bout d'un chemin invisible au plafond (gravité + textures) ; réserve (textures + clipping) ; corniche (textures + rennes) |
| 5 Désynchronisation | 130 s | + retour en arrière | les cadeaux sont dans une cave à -5 m aux murs indestructibles, suspendue dans le vide (pas de plafond au-dessus du vide) : sauter, prendre, revenir en arrière ; cheminée de la rive ; cheminée flottante (livrer en plein saut) ; cheminée flottante haute (sauter du haut des rennes) |
| 6 Hors limites | 140 s | + monde qui boucle | ouvertures face à face dans les murs ouest et est, la cheminée est dans un compartiment fermé côté pièce ; gouffre sans plafond qui ramène par le haut sur un pilier de 6 m ; compartiment sud fermé (clipping au nord + boucle) |
| 7 Mise à l'échelle | 150 s | + miniature | cloison indestructible avec un conduit de 0,5 m ; armoire serveur fermée, conduit à 4,2 m au sommet de l'escalier de rennes (rennes + miniature, retour en arrière pour ressortir, ou trappe au sol de l'armoire pour abandonner) ; coin fermé par des baies de 7,5 m sous un plafond à 8 m (miniature + gravité). La partie est et le mur ouest ont des murs indestructibles (pas de raccourci noclip + monde qui boucle) |
| 8 Interblocage | 170 s | + tout se fige | couloir de deux presses trop rapides (figer deux fois) ; plateforme mobile vers une île balayée par un laser du sol au plafond ; ascenseur rapide vers une corniche (figer pour monter et descendre) |

**Mode histoire** (`firstStoryLevel()` = 9) : après le tutoriel, les 8 bugs sont disponibles à chaque niveau (pas de nouveau bug, pas de clignotement NOUVEAU). Les titres disent « Histoire N » au lieu de « Niveau N », l'écran de fin annonce le mode histoire puis le test suivant. Le menu Choisir un niveau passe en éléments serrés (`Menu::compact()`) pour tenir en 720 px. **Indices** : `chimney(E, pos, size, "indice")` attache un indice à une cheminée (`chimneyHint()`). Après 60 s sans livraison (`kHintDelay`, compteur remis à zéro à chaque livraison), le HUD affiche l'indice de la cheminée non livrée la plus proche, en fondu, au-dessus de la barre du bas.

| Histoire | Chrono | Cheminées et ce qu'elles demandent |
|---|---|---|
| 1 Recette (niveau 9) | 200 s | gouffre au milieu, ponts de rennes aller et retour ; réserve sans sol avec chemin invisible (clipping + textures) ; salle suspendue sous le plafond, murs jusqu'au plafond (gravité + clipping) ; bloc de 5,4 m sous un trou du plafond, haut de l'escalier de rennes trop loin sans la marche invisible (rennes + textures) |
| 2 Régression (niveau 10) | 220 s | murs extérieurs indestructibles. Chambre forte au sol sous un trou du plafond : gravité inversée + monde qui boucle, on sort par le haut et on revient par le sol, dedans ; sortie par la fente du sol (on retombe sur le toit). Puits de 2,5 m sous une grille percée de 50 cm (miniature), sortie par retour en arrière ou par la bonde (boucle). Ouverture du mur nord à 4 m, au sommet d'un escalier de rennes : le monde boucle dans un compartiment fermé au sud (rennes + boucle), sortie par retour en arrière ou par la bonde |
| 3 Montée en charge (niveau 11) | 220 s | salle des machines, conduit au ras du sol derrière un broyeur trop rapide (figer + miniature) ; salle noire sans sol, conduit de 50 cm sous le plafond, dalle invisible sous la cheminée (gravité + miniature + textures) ; salle suspendue d'une halle balayée en hauteur par deux lasers (figer + gravité + clipping) |
| 4 Mise en production (niveau 12) | 260 s | pare-feu fermé contre le mur ouest, on y entre par le mur est (clipping + boucle), deux presses en quinconce (figer deux fois) ; grenier, conduit à 4,2 m au sommet d'un escalier de rennes (rennes + miniature), sortie par retour en arrière ou par la trappe ; île invisible au-dessus d'un gouffre sans plafond, cheminée accrochée dessous (gravité + boucle + textures : on sort par le haut, on remonte par le bas jusque sous l'île) |

**Banc de test des niveaux** (`tests/level_test.cpp`, cible `level_test`, hors build par défaut) : sans fenêtre, il rejoue un scénario de commandes (marcher, sauter, activer un bug, ramasser, livrer) avec la vraie physique du lutin, les vrais glitchs et les vrais niveaux, au pas fixe du jeu, en tenant compte de la surchauffe, des chutes et des pièges. Il vérifie que chaque niveau du mode histoire se termine dans le chrono, et que les raccourcis évidents échouent (bloc sans marche invisible, puits sans miniature, chambre forte ou île sans boucle, lasers et presses sans figer...). Il vérifie aussi que chaque cheminée du mode histoire a un indice.

```
cmake --build build --target level_test --config Release
build/Release/level_test.exe        # Linux : build/level_test ; -v pour le détail, ou des numéros de niveau
```

Les solutions du tutoriel ont été vérifiées de la même façon : chaque cheminée est atteinte avec ses bugs, et bloquée sans eux.

## Glitchs livrés (`src/glitches/`)

| Touche | Nom | Effet | Fichier |
|---|---|---|---|
| 1 | `GRAVITY_OVERFLOW` | gravité inversée (relatif : `gravity = -gravity`) | `inverted_gravity.cpp` |
| 2 | `COLLISION_NOT_FOUND` | `noclip` : murs traversables, sol et plafond restent solides | `noclip.cpp` |
| 3 | `REINDEER_OVERFLOW` | chaque renne est copié 4 fois en escalier dans la direction de son `vel` (+0,8 m par copie) ; les copies sont retirées à l'arrêt | `duplicated_reindeer.cpp` |
| 4 | `TEXTURE_NOT_FOUND` | rendu fil de fer, révèle les plateformes cachées | `missing_textures.cpp` |
| 5 | `ROLLBACK_DESYNC` | instantané : ramène le lutin 3,5 s en arrière (historique enregistré dans `tick()`), garde le cadeau ; fantôme bleu de la position de retour | `rollback.cpp` |
| 6 | `ARRAY_OUT_OF_BOUNDS` | le monde boucle sur `world.boundsMin/Max` : sortir en x ou z fait revenir par le bord opposé ; 3 m sous le sol on retombe du plafond, 3 m au-dessus du plafond on remonte du sol | `wraparound.cpp` |
| 7 | `SCALE_NOT_FOUND` | lutin à 35 % de sa taille (pieds gardés au même endroit) | `scale.cpp` |
| 8 | `THREAD_DEADLOCK` | `world.frozen` : objets mobiles et pièges arrêtés | `deadlock.cpp` |

Glitch instantané (`instant()` vrai) : le moteur appelle `start` puis `stop` à l'appui, le panneau affiche INSTANT. `tick()` est appelé à chaque frame pour tout glitch débloqué, actif ou non.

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
