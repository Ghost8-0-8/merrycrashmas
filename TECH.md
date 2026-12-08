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
sudo dnf install gcc-c++ cmake git libX11-devel libXext-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel mesa-libGL-devel alsa-lib-devel
# Ubuntu / Debian
sudo apt install build-essential cmake git libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev libasound2-dev
```

Linux vérifié sous Ubuntu : g++ 15, aucun avertissement avec `-Wall -Wextra` (jeu et `level_test`), banc de test réussi, OpenGL par Mesa. Au lancement :

- Pas d'affichage (console, SSH, `DISPLAY` vide), affichage injoignable (tunnel `ssh -X` fermé) ou pilote sans OpenGL 3.3 : le jeu quitte avec un message clair dans le log et le code 1 au lieu de planter dans `InitWindow` (sonde GLFW avec une fenêtre invisible avant `InitWindow`, dans `src/main.cpp`). Le GLFW de raylib est en X11 seul par défaut : `DISPLAY` est obligatoire (XWayland sous Wayland) ; avec `cmake -B build -DGLFW_BUILD_WAYLAND=ON`, `WAYLAND_DISPLAY` suffit (`MCM_GLFW_WAYLAND`).
- Pas de périphérique audio (ni PulseAudio / PipeWire, ni ALSA) : aucun son n'est chargé, le jeu tourne muet (avertissement dans le log).
- Liens des crédits : `openLink` (`src/core/platform.*`) lance `xdg-open` en arrière-plan. Le `OpenURL` de raylib attend la fin de `xdg-open`, qui sans environnement de bureau (i3, sway...) garde la main jusqu'à la fermeture du navigateur : le jeu gelait. Windows : `OpenURL`.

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
  core/            contract.hpp, game.cpp (états, progression, caméra, HUD, panneau des bugs), menu.cpp, settings.cpp, particles.cpp,
                   ghost.cpp (fantôme du record), transition.cpp (changements d'écran), platform.cpp (écarts Windows / Linux) (Tâche 1)
  player/          lutin, mouvement, collisions, ombre (Tâche 1)
  level/           niveaux, rendu du niveau (éclairage, textures générées), npc.cpp (lutins PNJ),
                   bonus.cpp (fichiers corrompus cachés) (Tâche 1)
  glitches/        un fichier par glitch, registry (Tâche 2)
  ui/              HUD, assets, sons (Tâche 3)
  boss/            écran bleu final (Tâche 3)
tests/             banc de test des niveaux (sans fenêtre), script de capture (Tâche 1)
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

Boss : toujours le bouchon de la Tâche 3 (`bossDone()` vrai tout de suite, la finale mène directement à la victoire) ; une proposition existe sur la branche locale `proposition-boss`, non fusionnée.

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

- **États** (`src/core/game.cpp`) : Menu principal → Niveau ⇄ Pause → Niveau terminé (écran bleu : bilan, étoiles, bug débloqué ou test suivant) → niveau suivant… → Finale (niveau 13) → Boss (module de la Tâche 3) → Victoire (bilan de la tournée). Chrono écoulé : Défaite (Continuer, Réessayer ou Menu). Sous-menus Paramètres, Comment jouer et Choisir un niveau, accessibles depuis le menu principal ou la pause ; on revient à l'écran d'origine. Crédits depuis le menu principal et l'écran de victoire (`kAuthors` en haut de game.cpp) : noms qui apparaissent en cascade, clic sur un nom = son GitHub (`openLink`, voir Build : ne gèle pas le jeu sous Linux).
- **Menus** (`src/core/menu.cpp`) : widget générique, boutons, curseurs et cases, au clavier (flèches / ZQSD, Entrée ou Espace, Échap) et à la souris (survol, clic, glisser un curseur). Entrée et Espace ne valident qu'une fois vus relâchés depuis l'ouverture du menu, et pas pendant son fondu d'ouverture (`Menu::confirmPressed`) : Espace tenu pour un saut au moment où s'ouvre la fin de niveau ou la défaite ne clique pas le premier bouton. `Menu::fit(h)` resserre les lignes si besoin (jamais au-delà de la hauteur normale) pour que tout tienne en h px : Paramètres, refait à chaque image (plein écran), tient en 720 px avec l'aide. En jeu la souris est capturée, elle est libérée dans les menus. Échap ne quitte plus le jeu (`SetExitKey(KEY_NULL)`), il ouvre la pause ; tout est figé pendant la pause. En-têtes de section (`Menu::header`, dorés, sautés par la sélection). Menu principal : titre qui glitche (fixe si les flashs sont coupés), décor du niveau visible derrière, Continuer masqué au premier lancement. Choisir un niveau : en-têtes TUTORIEL et MODE HISTOIRE, cadenas sur les niveaux verrouillés, étoiles et meilleur temps à côté des autres, lignes resserrées (`Menu::compact()`) pour tenir en 720 px. Pause : niveau, cheminées, temps restant, plantages, et « Voir / cacher l'indice ». Pendant le boss aussi (Échap ou P, `bossPaused`) : le boss n'est plus mis à jour, menu sans indice ni Recommencer, Reprendre ramène au combat.
- **Paramètres** (`src/core/settings.cpp`) : sauvegardés dans `settings.cfg` (une ligne `clé valeur`, ignoré par git) dans le dossier de lancement, à la sortie du menu Paramètres, à F11, à chaque niveau atteint, à chaque record et en quittant. Clés : `mouseSensitivity`, `invertY`, `fov`, `masterVolume`, `musicVolume`, `sfxVolume`, `fullscreen`, `showFps`, `lighting`, `shakeIntensity`, `screenFlashes`, `showGhost`, `maxLevelReached` (Continuer, niveaux ouverts dans Choisir un niveau), et par niveau terminé `best<i>` (meilleur temps en s) et `stars<i>` (0 à 3), `bonus<i> 1` par fichier corrompu trouvé (voir Fichiers corrompus), pour 16 niveaux au plus (`Settings::kMaxSavedLevels`). Lecture robuste : clés inconnues, lignes illisibles et valeurs non finies (nan, inf) ignorées, valeurs bornées. À côté, un fichier `ghost<N>.dat` par niveau (voir Fantôme du record).
- **Transitions** (`src/core/transition.*`, `Game::transitionTo`, réglages `kTimings` en haut de transition.cpp) : niveau suivant, lancement depuis un menu (Continuer, Nouvelle partie, Choisir un niveau), Rejouer, Recommencer, Réessayer, R maintenu et Menu principal passent par un gros glitch d'écran (`startScreenGlitch`, sons de glitch au départ et à l'action) ; l'action a lieu au pic, cachée par l'effet. Trois vitesses : recommencement 0,45 s (R maintenu, Recommencer, Réessayer), menu 1 s (Rejouer, Menu principal), niveau 1,5 s (niveau suivant, lancement depuis un menu). Par-dessus, carte de titre façon démarrage de serveur : « > CHARGEMENT NIVEAU 3 » (« REDÉMARRAGE » pour Rejouer), nom du niveau en grand, barre de chargement pleine à l'action puis « OK » ; « CHARGEMENT » et « MENU PRINCIPAL » vers le menu, « REDÉMARRAGE » et « SERVEUR DU PÈRE NOËL » après la finale ; pas de carte pour un recommencement. Flashs coupés : fondu au noir doux à la place, sans son (descente, noir tenu, remontée : 0,12 / 0 / 0,2 s, 0,25 / 0,2 / 0,3 s, 0,3 / 0,35 / 0,35 s), l'action au noir, la carte suit le noir. Tant que l'action attend (`Transition::waiting`), tout est figé : entrées ignorées, un second clic ne relance rien, F9 ignoré ; un menu qui apparaît sous l'effet ne devient cliquable qu'une fois l'effet dissipé, et R encore enfoncé ne relance pas le niveau. Continuer (+60 s) et Reprendre restent immédiats.
- **Niveau** : livrer un cadeau dans chaque cheminée (`Entity::used`, ouverture verte une fois livrée). Un nouveau cadeau réapparaît sur la pile après chaque livraison. `world.stability` = progression sur l'ensemble des niveaux.
- **Chutes** : sortir du niveau (trou dans le sol, trou dans le plafond en gravité inversée, sortie par les murs extérieurs en noclip) ramène au départ ; le cadeau porté retourne sur la pile. Bandeau « SEGMENTATION FAULT ».
- **Pièges** (`Kind::Hazard` : presses et lasers, voir Rendu du niveau) : non solides, les toucher ramène au départ. Bandeau « KERNEL PANIC ».
- **Orientation de départ** (`spawnYaw()` de level.hpp, `setPlayerFacing`) : au début du niveau et après un plantage (chute, piège, surchauffe), le lutin et la caméra regardent vers la suite du niveau (de gauche à droite, le niveau 0 face à l'atelier), quel que soit leur cap d'avant (fin du niveau précédent, chute). Caméra posée net (`camSnap`), même si le départ est tout près. Le retour en arrière garde le cap (`resetPlayerMotion()` ne touche pas à la direction).
- **Objets mobiles** (`mover()` dans level.cpp) : va-et-vient en cosinus (`origin`, `travel`, `period`, `phase`), mis à jour par `updateMovers()` avant le lutin. Une plateforme solide emporte le lutin posé dessus et sort celui qu'elle percute par l'axe le plus court (dessus si elle monte sous lui). Jamais dans un autre solide : sinon `unstickPlayer()`, et sans place libre il est écrasé (retour au départ, « KERNEL PANIC »). Tout s'arrête quand `world.frozen` est vrai.
- **Tapis roulants et ressorts** (level.cpp, `conveyor`, `spring`) : des `Kind::Floor` (indestructibles, même en noclip) reconnus à leur `Entity::model`, codes libres après le sol enneigé (-10) : -11 tapis roulant, -12 ressort tourné vers le haut, -13 ressort accroché dessous pour la gravité inversée (prévu, aucun niveau ne l'utilise encore). Tapis : dessus à 0,15 m (`kBeltHeight`, marche franchie sans sauter), `Entity::vel` = sa vitesse horizontale ; `updateBelts` (appelé par `updateMovers`) emporte le lutin posé dessus en gravité normale, le laisse glisser sous ses pieds s'il est contre un mur, et lui laisse l'élan du tapis quand il le quitte (saut, bout du tapis) : on ne remonte pas un tapis trop rapide en sautillant. Pas d'élan après une téléportation (plus de 1 m depuis le dernier pas sur le tapis). Ressort : 1,2 m de côté et 0,4 m de haut (il faut sauter dessus). `updatePlayer` note les solides sur lesquels le lutin se pose pendant le sous-pas et appelle `springBounce()` (level.hpp) : rebond de 4 m (`kSpringHeight`), 5,5 m si Espace est tenu (`kSpringHigh`), quelle que soit la taille du lutin, sans saut coyote en plus ni poussière d'atterrissage ; rien s'il est posé sur le dos du ressort. Figés par THREAD_DEADLOCK : le tapis s'arrête (et ne donne plus d'élan), le ressort devient un sol comme un autre.
- **Lutins PNJ** (`src/level/npc.*`, réglages en haut de npc.cpp) : décor animé, pas des `Entity` (aucune collision), posés par les fonctions de niveau avec `addNpc(pieds, répliques, bonnet, taille)`, un par niveau, deux au niveau 0 et à la finale (16 en tout). Planches du lutin du joueur (ligne du repos seulement), bonnet recoloré au chargement (rouge, bleu, violet, doré, vert, `loadNpcs`). Ils respirent, se tournent vers le lutin à moins de 9 m (`kLookRange`) et parlent quand il approche : bulle à moins de 3 m (`kTalkOn`), qui disparaît au-delà de 3,8 m (`kTalkOff`), jamais à travers un mur ou un sol visible ; une réplique toutes les 4,5 s (`kLineTime`), la suivante à chaque nouvelle visite, petit saut quand il commence à parler. Nom et répliques (4 par jeu, sans accents : la police n'en a pas) dans `kTalks`. Mis à jour par `updateMovers` (animation et regard figés en deadlock), dessinés par `drawLevel` (boîte verte en fil de fer avec TEXTURE_NOT_FOUND, cachés devant une face de la vue en coupe ou à moins de 0,8 m de la caméra). Bulles en 2D (`Game::drawNpcTalk`, sous le HUD), estompées sur la barre du bas, le bandeau, le message central et le panneau des bugs ; seulement en jeu, pas pendant le crash de fin de niveau.
- **Fichiers corrompus** (`src/level/bonus.*`, `kSpots` en haut de bonus.cpp, `Game::bonusFx`) : un fichier caché par niveau, du niveau 1 à la finale (13, aucun au niveau 0), `corrupt_<NN>.dat`, qu'on n'atteint qu'en détournant un bug (le bug à utiliser est en commentaire de chaque cachette). Hors des objectifs : pas d'entité, pas de flèche ni de pastille hors champ ; feuille verte qui flotte, tourne et glitche, avec une lueur discrète vue à travers les murs (fil de fer avec TEXTURE_NOT_FOUND). Ramassé au contact (`updateBonus`, à chaque pas) : particules, message « FICHIER CORROMPU RÉCUPÉRÉ », son. Un plantage (chute, piège, surchauffe) le remet à sa place, message « FICHIER CORROMPU PERDU ». Il ne compte qu'une fois le niveau terminé (`bonusFinishRun` dans `finishRun`, comme les étoiles) : rien après F5, pour la session seulement en mode jury, `bonus<i> 1` dans `settings.cfg` sinon (rien d'écrit en mode capture). Affichage : en jeu, icône discrète en bas à gauche (contour gris « fichier corrompu ? », puis le nom en vert) ; fin de niveau, sur la ligne des bugs déclenchés (récupéré, déjà récupéré ou pas trouvé) ; Choisir un niveau, icône pleine ou en contour à côté du meilleur temps et total « Fichiers corrompus : n / 13 » en haut à droite ; Victoire, « Fichiers corrompus récupérés : n / 13 ».
- **Taille du lutin** : la vitesse suit `sqrt(taille)` et le saut suit la taille. La caméra se rapproche quand il rapetisse. Le lutin franchit seul une marche de moins de 0,3 m (à sa taille), utile pour monter sur une plateforme mobile.
- **Lutin coincé** (`Game::toggleGlitch`, `unstickPlayer()`) : couper un bug qui laisserait le lutin dans un solide (clipping coupé dans un mur, retour à la taille normale sous un conduit) est refusé, bandeau « ACCESS DENIED » : il faut d'abord se dégager. Quand un solide apparaît sur le lutin (copie de renne) ou que le lutin est déplacé dans un solide (retour en arrière, monde qui boucle), `unstickPlayer()` le sort par la face la plus proche (1,2 m max, on préfère remonter dessus), sinon cherche la position libre la plus proche (3 m max) ; à l'activation d'un bug, sans place libre, le bug ne s'active pas (« OUT OF MEMORY »). Vaut pour tous les glitchs, sans connaître leur nom.
- **Guidage** : écran titre, bandeau de titre et de consigne au début de chaque niveau, barre d'objectif en bas (objectif, niveau, cheminées), invite « [E] Ramasser / Livrer ». Objectifs du moment (cadeaux mains vides, cheminées cadeau en main) : flèches 3D qui flottent avec un halo (la plus proche plus grosse), anneaux qui s'élargissent, colonne de lumière dégradée au-dessus des cheminées. Trois chevrons au sol autour du lutin pointent vers l'objectif le plus proche. Hors champ : pastille au bord de l'écran (icône cadeau ou cheminée, pointe vers la cible, distance en mètres) ; toutes les cheminées restantes, ou le cadeau le plus proche.
- **Panneau des bugs** (à droite, `drawGlitchPanel`, hauteurs `kPanelHeader`, `kRowShort`, `kRowLong` en haut de game.cpp) : une ligne compacte par bug débloqué (carré de touche à la couleur du bug, nom, état ON / OFF / INSTANT / NOUVEAU). La ligne se déplie avec la description quand le bug est actif ou vient d'être débloqué. Dessous : « +N bugs verrouillés », la jauge « CHARGE SERVEUR » (dès 2 bugs) avec le rythme de chauffe, et le rappel des touches les 15 premières secondes (`kFooterTime`). Pas de panneau au niveau 0.
- **Surchauffe** (`Game::updateHeat`, réglages en haut de game.cpp) : `heat` monte de 8 %/s par bug actif au-delà du premier (2 bugs : 12,5 s, 3 bugs : 6 s), redescend de 5 %/s avec un seul bug et de 20 %/s sans bug. Les bugs instantanés ne comptent pas. À 100 % : tous les bugs coupés, retour au départ, bandeau « CPU OVERHEAT ». Remise à zéro à chaque début de niveau. Jauge aussi au-dessus du lutin (`drawHeatGauge`, là où le joueur regarde) : « SURCHAUFFE DANS x s », puis « COUPE UN BUG ! » au-delà de 75 % (`kHeatWarning`, les bugs actifs sont alors cerclés de rouge dans le panneau, fixe si les clignotements sont coupés), « refroidit » avec un bug ou moins. Le lutin fume au-delà de 50 %. Finale, phase 2 : voir Niveaux.
- **Collisions** : boîtes alignées sur les axes, résolues axe par axe, en sous-pas de 1/120 s max (pas de traversée des dalles fines après un à-coup). Un solide dans lequel le lutin était déjà avant le pas (poussé, téléporté) est ignoré : il en sort en marchant au lieu d'être téléporté de l'autre côté. Après une téléportation (départ, retour au départ, retour en arrière), `resetPlayerMotion()` oublie l'état du saut. `Kind::Floor` (sol, plafond, baies serveur : indestructible, en brique) et `Kind::Reindeer` sont toujours solides, `Kind::Wall` est traversable quand `world.noclip` est vrai. `Gift` et `Chimney` ne sont pas solides.
- **Saut et déplacement** (`src/player/player.cpp`, réglages en haut du fichier) : légère inertie (vitesse max en 0,1 s, contrôle un peu réduit en l'air) ; saut de 1,4 m Espace maintenu (à taille normale), environ 1 m sur un simple appui (gravité doublée en montée après 0,1 s si Espace est relâché) ; coyote time de 0,1 s après avoir quitté un bord ; un appui sur Espace jusqu'à 0,12 s avant l'atterrissage est mémorisé. Les commandes arrivent par `PlayerInput` (lu une fois par image), `updatePlayer()` renvoie les événements du pas (`PlayerEvents` : saut, atterrissage, pas, cadeau ramassé, livraison). Sprite écrasé à l'atterrissage et étiré au saut.
- **Ombre** (player.cpp, réglages « Ombre » en haut du fichier) : disque doux (plein au centre, fondu au bord) sous le lutin, projeté dans le sens de la gravité sur la surface où il retomberait (au plafond en gravité inversée), plus petit et plus pâle avec la distance, rien au-delà de 12 m. Au bord d'une plateforme, le disque s'arrête au bord (rien ne pend au-dessus du vide), sans coupure au raccord de deux dalles. En l'air : empreinte des pieds sur la surface d'arrivée, et pointillés des pieds à l'ombre au-delà de 1,5 m. Pas d'ombre au-dessus du vide, sauf avec le monde qui boucle : anneau orange là où le lutin retombera. Les plateformes cachées n'en reçoivent pas tant que les textures sont là (sinon le chemin serait dévoilé), en fil de fer l'ombre devient un cercle.
- **Ressenti du lutin** (player.cpp) : pose de saut tirée de la vitesse verticale ; longue chute : pose de chute tenue, réception jambes tendues seulement à moins de 0,5 m du sol (`kLandPose`), sprite étiré en chute rapide (`kFallStretch`). Penche jusqu'à 8° en course latérale vue de la caméra (`kLean`), annulé pendant le roulis de la gravité ; le sprite s'incline vers la caméra quand elle plonge (`kTiltStart`, `kTiltFull`) et n'est plus dessiné si elle est à moins de 0,9 m (`kNearCamera`). Poussière en anneau au saut et à l'atterrissage (plus large selon le choc), gerbe de poussière au dérapage (demi-tour en pleine course), étincelles quand la tête cogne un plafond. Le cadeau porté suit la taille affichée du lutin et rebondit à chaque pas.
- **Retours visuels** (`Game::feedback`, réglages en haut de game.cpp) : secousse de caméra (`shake`, amplitude en shake², multipliée par le réglage « Secousses »), flash plein écran et parasites, qui décroissent seuls. Activer un bug : flash de sa couleur (une par bug) ; le couper : plus léger ; plantage (chute, piège, bug refusé, bandeau court) : flash rouge et parasites ; surchauffe : le plus fort. La gravité qui s'inverse élargit le champ de vision un instant. Au-delà de 50 % de surchauffe, l'écran se brouille de plus en plus ; il grésille aussi sous 10 s de chrono et pendant le crash de fin de niveau. Les parasites passent par une `RenderTexture` (bandes décalées, couleurs séparées, lignes de balayage), seulement quand il y en a : sinon rendu direct avec MSAA. Motifs changés 10 fois par seconde au plus.
- **Effets** (`src/core/particles.cpp`, `Game::playerFx`) : particules en petits cubes (poussière aux pas, au saut et à l'atterrissage, étincelles au ramassage, confettis à la livraison et en fin de niveau, éclats rouges sur un piège, nuage de pixels au déclenchement d'un bug), neige dans chaque pièce (au village, pas dans l'atelier : `workshopInterior`, `Particles::setSnowShelter`). Elles suivent la gravité du monde. Avec THREAD_DEADLOCK elles restent sur place mais s'éteignent quand même (un nuage ne cache pas le lutin pendant tout le gel), la neige reste suspendue. Caméra : secousses (atterrissage lourd, piège, bug, livraison), hauteur lissée pendant les sauts. Écran : flash doré à la livraison, texte « Livré ! » qui monte.
- **Effets par bug** : la caméra roule pendant le retournement de gravité, le lutin grésille en cyan en noclip, la taille du sprite suit la miniaturisation en douceur (la collision change aussitôt), l'écran se teinte de bleu avec un vignettage et les pièges figés tremblent en deadlock, éclats aux bords de sortie et d'arrivée quand le monde boucle, retour en arrière : aperçu permanent (hologramme du lutin dans un faisceau à l'arrivée, cadran au sol dont l'aiguille tourne à l'envers, deux échos pâles sur le chemin, traînée lumineuse au sol parcourue d'étincelles qui remontent vers le passé, masqué si l'arrivée est à moins de 0,6 m) ; au déclenchement, traînée de particules bleues, vue qui se resserre puis revient et effet cassette rembobinée 0,55 s (teinte bleue, bandes de bruit, « ◀◀ REWIND »). `drawPlayerGhost()` dessine la silhouette du lutin en additif (le shader des sprites jette les pixels à moins de 50 % d'opacité : l'alpha dose la luminosité).
- **Physique à pas fixe** (`Game::updatePlaying`) : la physique avance par pas de 1/120 s, quel que soit le nombre d'images par seconde (même hauteur de saut à 30 ou 240 FPS). Les commandes sont lues une fois par image (`readPlayerInput`), un appui n'est consommé que par un seul pas. À l'affichage, le lutin et les objets mobiles sont interpolés entre les deux derniers pas (sauf téléportation).
- **Caméra** (`Game::updateCamera`, réglages « Caméra » en haut de game.cpp) : troisième personne à 7 m (`kCamDistance`), jamais dans un solide ni derrière un mur. Le rayon lutin → caméra est testé (`unoccluded`, marge de 25 cm à taille normale, réduite pour le lutin miniature), la cible reste hors des dalles (conduits), et si la vue est bouchée le tangage change tout seul (à plat, plus bas ou par-dessus, `autoPitch`). Les corps invisibles (cheminées, chemins cachés) et les rennes ne la bloquent pas. Se rapproche vite quand un mur passe devant (`kCamPullIn`) puis recule doucement (`kCamEaseOut`), recule un peu pendant les grandes chutes (pas d'anticipation dans la direction de course : elle donnait mal à la tête). Posée net au début du niveau et après une téléportation (`camSnap`). Molette : zoom de 0,6 à 1,6 fois la distance (`kCamZoomMin`, `kCamZoomMax`) ; clic droit ou molette enfoncée : la caméra passe derrière le lutin en 0,3 s (`kRecenterTime`). La secousse tourne surtout la visée (la caméra bouge peu, donc pas à travers un mur) ; plongeon amorti à l'atterrissage (`camDip`, dosé par le réglage « Secousses »).
- **Vue en coupe** (level.cpp, `isOuterShell`, `cutAway`) : façon maison de poupée, la caméra peut reculer au-delà d'un mur extérieur (boîte entièrement hors de la pièce en x ou en z), en restant sous le plafond. Ce mur n'est alors pas dessiné, ni le décor plaqué contre lui. Il s'efface aussi quand le lutin est passé de l'autre côté (clipping vers le vide).
- **Plan d'ensemble** (`introCam`, `kIntroHold`, `kIntroBlend`, `kIntroSkip`) : en arrivant dans un niveau (pas en le recommençant avec R, Recommencer ou Réessayer ; Rejouer le montre), la caméra montre toute la pièce depuis dehors, côté départ, pendant 0,4 s, puis glisse vers le lutin en 1,1 s ; une commande (déplacement, saut, E, bug, souris) écourte le retour à 0,35 s. Le jeu tourne pendant ce temps, sans pastilles hors champ. Le plan attend la fin de la transition (glitch ou fondu au noir), et il est sauté si la vue de dehors est bouchée (histoire 4). **Plan de victoire** : pendant le crash animé de fin de niveau, la caméra tourne autour du lutin, plus près.
- **Aides de plateforme** : si la tête accroche de moins de 22 cm le bord d'un obstacle pendant un saut, le lutin glisse à côté ; s'il rate un rebord de moins de 30 cm (au sol ou en l'air), il se hisse dessus. Le cadeau porté balance avec un peu d'inertie.
- **Panneau des bugs et menus** : la ligne d'un bug s'illumine quand on l'active ou le coupe ; le bug du niveau clignote avec l'étiquette NOUVEAU jusqu'au premier essai (6 s maximum). Menus : fondu et glissement à l'ouverture, cadre de sélection qui glisse et grossit. Le lutin se tourne en douceur et ne change de sprite de direction qu'avec une marge (pas de clignotement en diagonale) ; la course s'anime à la vitesse réelle.
- **Paramètres d'effets** : « Secousses » (0 à 100 %), « Flashs et clignotements » (flashs, parasites à l'écran, grésillement ; coupé, les transitions deviennent un fondu au noir), « Éclairage » (coupé : monde dessiné sans le shader d'éclairage, ni lumières ni brouillard, rendu plat et plus léger ; `setWorldLighting`, appliqué aussitôt par `applySettings`) et « Fantôme du record », sauvegardés dans `settings.cfg` (`shakeIntensity`, `screenFlashes`, `lighting`, `showGhost`).
- **Rythme** : micro-pause de 70 ms à chaque livraison, crash animé de 1,1 s au ralenti avant l'écran bleu de fin de niveau, lutin qui se matérialise au départ et après une chute, cadeaux qui flottent, cheminées livrées qui fument, chrono géant qui pulse et écran qui grésille sous 10 s.
- **Gravité** : le saut (1,4 m) part toujours à l'opposé de la gravité. Quand la gravité est négative, la caméra se retourne et les commandes gauche/droite suivent.
- **Touches** : R maintenu 0,6 s recommence le niveau (`kRestartHold`, barre au centre de la zone de jeu ; un appui raté n'efface plus les livraisons, il faut relâcher R avant un second redémarrage), F11 bascule le plein écran (fenêtre sans bordure), molette et clic droit pour la caméra. Debug : F5 termine le niveau (ni étoile ni record ; finale : sans phase 2), F6 rend tous les bugs disponibles. Mode jury (F9, pour la soutenance) : tous les niveaux s'ouvrent dans le menu pour la session, badge en haut au centre ; ni la progression ni les records ne sont sauvegardés, même si F9 est coupé en cours de niveau (`juryRun`), mais les records de la session comptent pour le bilan de victoire (et donnent un fantôme de session, voir Fantôme du record). F9 est ignoré tant qu'une transition attend : un niveau verrouillé choisi en jury serait sinon sauvegardé. Les bugs se pilotent avec les touches 1 à 9 (8 glitchs dans le registre).
- **Étoiles et records** (`Game::finishRun`, réglages « Progression » en haut de game.cpp) : 3 étoiles par niveau : niveau fini, temps dans l'objectif (`levelPar()`), aucun plantage (chute, piège ou surchauffe, compteur `crashes`). Meilleur temps et meilleur nombre d'étoiles sauvegardés par niveau. En jeu, sous le HUD de la Tâche 3 (`drawRunHud`) : temps écoulé / objectif et plantages, chacun avec l'étoile encore possible ou perdue ; dessous, le temps du fantôme du record s'il y en a un (`drawGhostHud`).
- **Fantôme du record** (`src/core/ghost.*`, `Game::recordGhost`, `drawRecordGhost`, réglages `kGhost*` dans ghost.hpp et game.cpp) : la meilleure partie du niveau est rejouée au même chrono que le joueur (course contre son record). Enregistrement à chaque pas de physique, 30 échantillons par seconde de chrono (`kGhostRate`, 10 min au plus) : position, direction, taille et drapeaux (gravité inversée, en l'air, course) ; remis à zéro avec le chrono (R, Rejouer, Réessayer). Silhouette du lutin en doré pâle, en additif (`drawPlayerGhost` avec une `GhostPose` : tournée dans sa direction, course, pose de saut, à l'envers en gravité inversée, à sa taille), cachée par les murs, qui s'estompe tout près du lutin. Interpolée entre deux échantillons, sauf téléportation (plus de 1,5 m : plantage, monde qui boucle, retour en arrière) ; au bout de sa trajectoire, elle reste à l'arrivée et s'efface en 1,2 s. Visible en jeu et en pause, pas pendant le crash de fin de niveau. HUD : ligne « Fantôme : temps » sous les étoiles, grisée une fois le chrono dépassé ; les pastilles hors champ passent dessous.
  - Fichier `ghost<N>.dat` par niveau, à côté de `settings.cfg` (dossier de lancement, ignoré par git) : en-tête `MCMG`, version, niveau, fréquence, chrono et nombre d'échantillons, puis par échantillon x, y, z, direction et taille en float et un octet de drapeaux, petit-boutiste. Écrit dans un `.tmp` puis renommé ; absent, abîmé, d'une autre version ou d'un autre niveau : pas de fantôme (avertissement dans le log).
  - Écrit seulement quand une partie bat le record sauvegardé dans `settings.cfg` (`finishRun`) : ni avec F5, ni en mode jury, ni en mode capture. Toute partie qui bat le meilleur temps connu (sauvegardé ou de la session) devient aussi le fantôme du niveau en mémoire, mode jury compris : fantôme de session, que la démo de soutenance montre sans rien écrire.
  - Lié au record : `ghost<N>.dat` (lu une fois, `bestGhost`) n'est gardé que si son chrono est celui de `best<N>` dans `settings.cfg` au centième près ; sinon (`settings.cfg` effacé, abîmé ou remplacé), fantôme périmé, ignoré. Au début du niveau, un fantôme qui ne part pas à moins de 1,5 m du départ actuel vient d'une ancienne version du niveau : ignoré aussi (`dropStaleGhost`). Le fantôme de la session passe avant celui du disque.
- **Fin de niveau** : écran bleu façon Windows (`drawLevelCompleteText`) : étoiles qui apparaissent une à une avec un son, détail par étoile, bugs déclenchés, record (et l'ancien), puis à droite le bug débloqué, le test suivant ou la finale. Boutons : Niveau suivant (« Affronter l'écran bleu » avant la finale, « Continuer » après), « Rejouer (battre le record) », Menu principal.
- **Chrono** : niveau 0, le compte à rebours attend que le lutin entre dans l'atelier (`outsideWorkshop`, `Game::clockOn`) ; dehors, un bandeau raconte le contexte (atelier débordé, serveur qui plante) avec les touches et une ligne de plus (`bannerNote`), puis laisse place à la consigne du niveau à l'entrée. Le chrono du record et le fantôme, eux, partent dès le début. Bandeau « 30 SECONDES AVANT LE CRASH » une fois par niveau (`kTimeWarning`). Écoulé : écran CRASH TOTAL avec l'indice ; Continuer rend 60 s (`kExtendTime`) en gardant les livraisons et les bugs actifs (l'étoile du temps est perdue), Réessayer et Menu repartent de zéro.
- **Victoire** : bilan de la tournée (étoiles sur 42, temps total des records, rang : Stagiaire, Lutin confirmé, Chef d'atelier, Père Noël du code ; fichiers corrompus récupérés sur 13), confettis en continu.
- **HUD** (`drawPlayingHud`) : en haut à gauche, le HUD de la Tâche 3 sur un fond sombre, et dessous le suivi des étoiles. Message central (`toast`, 1,2 s) quand on active ou coupe un bug, dans un cadre à sa couleur, centré sur la zone de jeu (`playCenterX`, à gauche du panneau) et sous le bandeau s'il est affiché. Bandeaux qui glissent depuis la gauche : bleus pour l'intro du niveau et les avertissements (30 s, phase 2 de la finale), rouges avec un flash pour les plantages (SEGMENTATION FAULT, KERNEL PANIC, CPU OVERHEAT, ACCESS DENIED, OUT OF MEMORY). Les pastilles hors champ évitent le panneau, le HUD (ligne du fantôme comprise), le lutin et la barre d'indice. Pendant le crash de fin de niveau : ni objectif, ni bandeau, ni message central, ni jauge.

## Niveaux (`src/level/level.cpp`)

Chaque niveau est une fonction `levelN()` (tutoriel), `storyN()` (mode histoire) ou `finale()` qui pose ses boîtes avec `add(kind, x0, x1, y0, y1, z0, z1)` (bornes), plus des aides : `floorRect`, `ceilingRect`, `slab` (dalle indestructible percée de trous rectangulaires : sol, plafond, grille), `shell` (murs extérieurs, déclare aussi les limites de la pièce), `setRoom` (limites sans murs), `chimney`, `reindeer` (avec la direction de son escalier), `mover` (objet mobile), plateformes invisibles (`visible = false`). Les limites de la pièce (`world.boundsMin/Max`, du sol au plafond) servent au monde qui boucle. Les réglages (nom, consigne, chrono, nombre de bugs, hauteur, drapeau `finale`) sont dans `kLevels`, les temps objectifs (étoile du chrono) dans `levelPar()`.

| Niveau | Chrono | Objectif | Bugs | Cheminées et ce qu'elles demandent |
|---|---|---|---|---|
| 0 Premier jour au service colis | 75 s | 25 s | aucun | au sol ; sur un bloc par un escalier de caisses (départ dehors, dans le village) |
| 1 Le premier plantage | 75 s | 30 s | gravité | au plafond ; derrière un mur de 5,8 m (passer par le plafond) ; sur un pilier de 5 m (couper la gravité au-dessus) |
| 2 Fuite de mémoire | 90 s | 35 s | + clipping | réserve fermée près de la pile (clipping) ; salle suspendue à 4 m (gravité + clipping) ; bunker en brique au toit en bois, escalier de caisses jusqu'au toit : clipping sur le toit pour tomber dedans, sortie par le toit (gravité + clipping) |
| 3 Rennes en double | 110 s | 45 s | + rennes | gouffre de 6 m sans plafond, deux rennes font le pont aller et retour ; cheminée de l'autre rive ; pilier de 5 m, un troisième renne fait un escalier jusqu'à 4,2 m, on saute le dernier bout ; réserve (rennes + clipping) |
| 4 Écran noir | 150 s | 60 s | + textures | gouffre géant : chemin invisible au sol jusqu'à l'autre rive, entrée marquée par deux sucres d'orge (textures) ; cheminée suspendue au bout d'un chemin invisible au plafond (gravité + textures) ; corniche (textures + rennes) |
| 5 Désynchronisation | 130 s | 50 s | + retour en arrière | les cadeaux sont dans une cave à -5 m aux murs indestructibles, suspendue dans le vide (pas de plafond au-dessus du vide) : sauter, prendre, revenir en arrière ; cheminée de la rive ; cheminée flottante (livrer en plein saut) ; cheminée flottante haute (sauter du haut des rennes) |
| 6 Hors limites | 140 s | 55 s | + monde qui boucle | ouvertures face à face dans les murs ouest et est (sucres d'orge à l'ouest), la cheminée est dans un compartiment fermé côté pièce ; gouffre sans plafond qui ramène par le haut sur un pilier de 6 m ; compartiment sud fermé (clipping au nord + boucle) |
| 7 Mise à l'échelle | 150 s | 60 s | + miniature | cloison indestructible avec un conduit de 0,5 m ; armoire serveur fermée, conduit à 4,2 m au sommet de l'escalier de rennes (rennes + miniature, retour en arrière pour ressortir, ou trappe au sol de l'armoire pour abandonner) ; coin fermé par des baies de 7,5 m sous un plafond à 8 m (miniature + gravité). La partie est et le mur ouest ont des murs indestructibles (pas de raccourci noclip + monde qui boucle) |
| 8 Interblocage | 170 s | 70 s | + tout se fige | couloir de deux presses trop rapides (figer deux fois) ; plateforme mobile vers une île balayée par un laser du sol au plafond ; ascenseur rapide vers une corniche (figer pour monter et descendre) ; tunnel bas (toit à 1,9 m) dont le sol est un tapis roulant à 10 m/s, plus rapide que le lutin, qui le jette dans la fosse de l'entrée (figer le tapis, sauter la fosse, marcher jusqu'à la cheminée) |

**Mode histoire** (`firstStoryLevel()` = 9) : après le tutoriel, les 8 bugs sont disponibles à chaque niveau (pas de nouveau bug, pas de clignotement NOUVEAU). Les titres disent « Histoire N » au lieu de « Niveau N » (« Finale » pour le niveau 13), l'écran de fin annonce le mode histoire puis le test suivant.

**Indices** : chaque cheminée a un indice, tutoriel compris (`chimney(E, pos, size, "indice")`, lu par `chimneyHint()`). Après 25 s sans livraison dans le tutoriel (`kTutorialHintDelay`) et 60 s dans le mode histoire (`kHintDelay`), compteur remis à zéro à chaque livraison, le HUD affiche l'indice de la cheminée non livrée la plus proche, en fondu, au-dessus de la barre du bas (masqué quand une action E est proposée). Il est aussi dans la pause (« Voir / cacher l'indice ») et sur l'écran de défaite, avec la consigne du niveau à défaut.

| Histoire | Chrono | Objectif | Cheminées et ce qu'elles demandent |
|---|---|---|---|
| 1 Recette (niveau 9) | 200 s | 80 s | gouffre au milieu, ponts de rennes aller et retour ; réserve sans sol avec chemin invisible (clipping + textures) ; salle suspendue sous le plafond, murs jusqu'au plafond (gravité + clipping) ; bloc de 5,4 m sous un trou du plafond, haut de l'escalier de rennes trop loin sans la marche invisible (rennes + textures) ; pilier de 5 m sous un autre trou du plafond (la gravité inversée fait sortir du niveau), sommet fermé par une cage en bois : ressort au pied, Espace tenu pour monter assez haut, clipping à travers la cage (ressort + clipping) |
| 2 Régression (niveau 10) | 220 s | 90 s | murs extérieurs indestructibles. Chambre forte au sol sous un trou du plafond : gravité inversée + monde qui boucle, on sort par le haut et on revient par le sol, dedans ; sortie par la fente du sol (on retombe sur le toit). Puits de 2,5 m sous une grille percée de 50 cm (miniature), sortie par retour en arrière ou par la bonde (boucle). Ouverture du mur nord à 4 m, au sommet d'un escalier de rennes : le monde boucle dans un compartiment fermé au sud (rennes + boucle), sortie par retour en arrière ou par la bonde |
| 3 Montée en charge (niveau 11) | 220 s | 90 s | salle des machines, conduit au ras du sol derrière un broyeur trop rapide (figer + miniature) ; salle noire sans sol, conduit de 50 cm sous le plafond, dalle invisible sous la cheminée (gravité + miniature + textures) ; salle suspendue d'une halle balayée en hauteur par deux lasers (figer + gravité + clipping) |
| 4 Mise en production (niveau 12) | 260 s | 105 s | pare-feu fermé contre le mur ouest, on y entre par le mur est (clipping + boucle), deux presses en quinconce (figer deux fois) ; grenier, conduit à 4,2 m au sommet d'un escalier de rennes (rennes + miniature), sortie par retour en arrière ou par la trappe ; île invisible au-dessus d'un gouffre sans plafond, cheminée accrochée dessous (gravité + boucle + textures : on sort par le haut, on remonte par le bas jusque sous l'île) |

**Finale** (niveau 13 « Écran bleu », 240 s, objectif 90 s, `LevelInfo::finale`) : salle du serveur central aux murs extérieurs indestructibles, écran bleu géant sur le mur est (`kScreenModel`), conduits de 50 cm face à face au ras du sol dans les murs nord et sud. Trois cheminées à deux bugs : cœur du serveur sur une estrade de 2,5 m, dans une cage de verre qui monte au plafond (gravité + clipping : marcher au plafond, traverser la cage, retomber) ; pile qui déborde, compartiment fermé contre le mur sud (miniature + boucle : sortir par le conduit nord, le monde boucle et pose le lutin dedans) ; pare-feu sur une corniche de 4,2 m le long du mur nord, au sommet d'un escalier de rennes, presse trop rapide devant la cheminée (rennes + figer). Une fois tout livré, `crashPhase` (game.cpp) : le niveau ne se termine pas, bandeau « PHASE 2 : FAIS PLANTER LE SERVEUR », la charge monte deux fois plus vite (`kCrashPhaseHeat`, 2 bugs : 6 s, 3 bugs : 3 s) et 100 % termine le niveau au lieu de tout couper. Jauges « CRASH DU SERVEUR » et « PLANTAGE DANS x s », plus d'alerte de surchauffe, indice dédié (`kCrashPhaseHint`), l'écran géant vacille et sa lumière vire au violet. Écran de fin « FINALE TERMINÉE », puis Boss (Tâche 3) et Victoire.

**Banc de test des niveaux** (`tests/level_test.cpp`, cible `level_test`, hors build par défaut) : sans fenêtre, il rejoue un scénario de commandes (marcher, sauter, activer un bug, ramasser, livrer) avec la vraie physique du lutin, les vrais glitchs et les vrais niveaux, au pas fixe du jeu, en tenant compte de la surchauffe (phase 2 de la finale comprise), des chutes et des pièges, et ramasse les fichiers corrompus au contact. 79 scénarios :

- une solution par niveau, de 0 à 13, terminée dans le chrono (finale : trois cheminées, puis serveur planté) ; elle échoue si elle ramasse le fichier corrompu du niveau (il ne doit pas être sur le chemin) ;
- 30 raccourcis qui doivent échouer : plafond ou mur sans gravité, réserve ou bunker sans clipping, gouffre sans rennes, cave sans retour en arrière, compartiment ou gouffre du niveau 6 sans boucle, conduit sans miniature, presses sans figer, tapis roulant sans figer ou en sautillant, bloc sans marche invisible, pilier de l'histoire 1 sans tenir Espace, avec le ressort figé, sans clipping ou par le plafond (trois essais depuis le bord du trou), salle suspendue sans clipping, puits sans miniature, chambre forte ou île sans boucle, lasers et pare-feu sans figer, et pour la finale : cœur sans clipping, pile sans boucle, corniche sans rennes, pare-feu sans figer, serveur debout avec un seul bug ;
- un fichier corrompu par niveau, de 1 à 13 (13, `bonusScenarios`) : le scénario le ramasse et finit au sol, tous les bugs coupés ; un niveau qui cache un fichier sans scénario qui l'atteint est un échec ;
- un indice pour chaque cheminée, niveau par niveau (14) ;
- les lutins PNJ (1) : chacun posé sur un sol visible, à l'écart des solides, des pièges (toute leur course), des cadeaux, des cheminées et du départ ;
- le fantôme du record (7, `ghostTests`) : enregistrement pendant la solution du niveau 1, rejeu au chrono collé à la vraie trajectoire, téléportation sans glissade, fichier en aller-retour, fichiers absents ou abîmés ignorés (rien d'écrit en mode capture), fantôme du disque lié au record de `settings.cfg`, fantôme d'un niveau modifié ignoré (il ne part pas du départ actuel). Il écrit `ghost_test.dat` et les deux derniers emplacements `ghost<N>.dat` dans le dossier courant, puis remet en place les fichiers du joueur.

L'île au laser et l'ascenseur du niveau 8 passent sans figer : ils n'ont pas de raccourci. Avec des numéros de niveau, seuls leurs scénarios tournent, fichiers corrompus compris (ni indices, ni lutins PNJ, ni fantôme).

```
# Windows (Visual Studio)
cmake --build build --target level_test --config Release
build/Release/level_test.exe        # -v pour le détail, des numéros de niveau, -s42 pour une autre graine
# Linux
cmake --build build --target level_test -j
./build/level_test
```

## Rendu du niveau (`src/level/level.cpp`)

Réglages en haut de level.cpp. Murs (`Kind::Wall`) en lambris de bois, blocs indestructibles (`Kind::Floor`) en brique, sols en moquette (une couleur par niveau du tutoriel, `kCarpetBases` ; le mode histoire et la finale gardent la première). Textures générées au chargement (`loadLevel`), rien à fournir dans `assets/`.

- **Éclairage** (`kLighting`, `updateLights`, shader `kWorldFs`) : sur la géométrie seulement, jamais sur les sprites, les effets additifs ni le fil de fer. Lumière de base (`kAmbient`) et 8 lumières ponctuelles au plus (`kMaxLights`) : le lutin, le foyer qui scintille, l'écran de la finale, puis les plus proches du lutin parmi les pièges (rouge qui pulse, bleu fixe si figés), les cheminées (orange à livrer, cadeau en main ; verte une fois livrée) et les piles de cadeaux. Brouillard de 6 à 26 m au-delà de la cible de la caméra (`kFogNear`, `kFogFar`, 40 % au plus), noir 12 m sous le sol le plus bas (`kDepthDark`, gouffres). Shader refusé par le pilote : rendu sans éclairage, avec un avertissement dans le log. Réglage « Éclairage » coupé (`setWorldLighting`, appelable avant `loadLevel`) : même rendu sans éclairage.
- **Abîme** (`drawVoid`) : sous les gouffres, puits de brique qui s'assombrit jusqu'à -10,5 m, fond noir, grille rouge qui pulse et défile, cubes de données qui remontent. Les dalles de sol cachent tout sauf les trous : rien à régler par niveau. Une paroi n'est pas dessinée si la caméra ou le lutin est de l'autre côté. Animé par l'horloge des objets mobiles (figé en deadlock) ; en fil de fer, la grille seule.
- **Pièges et plateformes** (`drawPress`, `drawLaser`, `drawMovingPlatform`) : presse en acier, bande à rayures jaunes et noires, liseré rouge qui pulse, emprise rayée au sol plus marquée quand la presse est en haut ; laser : rails émetteurs en haut et en bas, faisceaux lumineux tous les 40 cm, en additif ; plateforme mobile en acier, bordure rayée, feux d'angle qui clignotent, chevrons dans le sens du mouvement. Figés : bleus, et les pièges tremblent.
- **Tapis roulants et ressorts** (`drawConveyor`, `drawSpring`) : tapis en caoutchouc sombre sur un socle en acier, bords rayés, rouleaux aux bouts, chevrons jaunes qui défilent avec lui (encore visibles en fil de fer) ; ressort : socle en acier, spirale, plateau rouge à bord rayé et liseré qui pulse, écrasé au rebond puis qui oscille. Figés : chevrons immobiles et bleus, ressort bleu, écrasé sous le lutin posé dessus.
- **Bugs à l'écran** : TEXTURE_NOT_FOUND pose un damier magenta et noir « texture manquante » sur les sols (le sol se distingue du vide), arêtes colorées par type, plateformes cachées en bleu quadrillé tous les 50 cm. COLLISION_NOT_FOUND teinte en cyan les murs traversables (lueur additive sur les mêmes sommets que le bois : pas de scintillement en vue rasante, arêtes qui pulsent) ; la brique ne change pas.
- **Lueurs** (`drawGlow`, `drawGlows`) : halos additifs sans écriture de profondeur pour les ampoules du plafond, le foyer (et sa flaque de lumière au sol), les cadeaux et les flèches d'objectif. Ombres au sol sous les cadeaux et les rennes posés.
- **Détails** : niveau 0, l'établi et une caisse grésillent en fil de fer 0,12 s toutes les 4 s après la première livraison (`kCoughModel`, `serverCoughs`) ; sucres d'orge à l'entrée des passages secrets (niveaux 4 et 6) ; finale, écran bleu géant (texture générée) et vitres de la cage du cœur (`kGlassModel`, dessinées en dernier).

## Mode capture (outil de dev)

Variable d'environnement `MCM_CAPTURE` (lue par `readCapture()` dans `src/main.cpp`, appliquée par `Game::captureStart`) : le jeu lance la scène demandée, avance à pas fixe de 1/60 s, écrit une image PNG à chaque instant demandé, puis quitte. Son coupé, pas de plein écran, `settings.cfg` et `ghost<N>.dat` jamais écrits (`setSettingsReadOnly`, `settingsReadOnly`), fenêtre cachée et sans focus (`FLAG_WINDOW_HIDDEN`, `FLAG_WINDOW_UNFOCUSED`) : rien ne s'affiche, ni clavier ni souris n'y arrivent.

| Option | Effet |
|---|---|
| `level=N` | niveau lancé (sans : menu principal) |
| `t=0.5,2` | instants des images en secondes (1 par défaut) |
| `out=chemin` | `chemin.png`, ou `chemin_1.png`, `chemin_2.png`... s'il y a plusieurs instants |
| `bugs=1,4` | touches de bugs appuyées au début |
| `pos=x,y,z`, `yaw=a`, `pitch=a` | lutin placé, cap et tangage de la caméra (radians) |
| `move=avant,côté` | commande de déplacement constante (-1 à 1) |
| `menu=nom` | `main`, `levels`, `pause`, `complete`, `victory`, `defeat`, `credits`, `controls`, `settings` |
| `banner=0` | sans le bandeau d'intro |
| `intro=1` | avec le plan d'ensemble (coupé sinon), aussi à l'arrivée d'une transition (`go=`) |
| `done=1`, `delivered=1` | cheminées déjà livrées : crash de fin de niveau, ou phase 2 de la finale |
| `crashes=N` | plantages déjà comptés (étoiles) |
| `hint=1` | indice affiché dans la pause |
| `jury=1` | mode jury actif |
| `flashes=0` | réglage « Flashs et clignotements » coupé (transitions en fondu au noir) |
| `light=0` | réglage « Éclairage » coupé |
| `ghost=0` | réglage « Fantôme du record » coupé |
| `ghostout=chemin` | à la fin, écrit la trajectoire de la partie capturée (fichier fantôme) ; copiée en `ghost<N>.dat` dans le dossier du jeu, une autre capture du niveau N la rejoue (en mode capture, le fantôme du disque est pris tel quel, sans le record de `settings.cfg`) |
| `from=N` | avec `level=`, le niveau N est joué d'abord (le lutin court 0,5 s vers la caméra), puis on passe au niveau demandé : vérifie l'orientation de départ |
| `go=action` | transition lancée à t = 0 comme par le joueur : bouton du menu ouvert (`next`, `replay`, `restart`, `main`, `continue`, `new`, ou un numéro de niveau comme dans Choisir un niveau) ou `hold` (R maintenu en jeu) |

Script Windows `tests/capture.ps1` : lance `build/Release/merry_crash_mass.exe` (sinon `build/merry_crash_mass`, `-Exe` pour un autre chemin) depuis la racine du repo, crée le dossier de sortie, attend 60 s au plus et affiche le code de sortie.

```
powershell -NoProfile -File tests/capture.ps1 -Spec "level=9 t=0.5,2 banner=0" -Out shots/l9
MCM_CAPTURE="level=9 t=1 out=shot" ./build/merry_crash_mass     # sans le script (Linux)
```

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
| 8 | `THREAD_DEADLOCK` | `world.frozen` : objets mobiles, pièges et tapis roulants arrêtés, ressorts sans rebond, lutins PNJ figés | `deadlock.cpp` |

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
