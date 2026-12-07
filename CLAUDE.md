# Merry Crash Mass : consignes pour Claude

Jeu **3D** en C++17 + raylib 5.5 pour la Game Jam de Noël d'Epitech (fin mardi 16h). Concept dans `README.md`, technique dans `TECH.md` : les lire avant toute tâche non triviale.

## Règles d'équipe (non négociables)

- **Chacun ne modifie que ses dossiers.** Demander à l'utilisateur sur quelle tâche il travaille avant d'éditer. Si une modification touche un autre dossier, la proposer au lieu de la faire.
  - Tâche 1 Moteur : `CMakeLists.txt`, `src/main.cpp`, `src/core/`, `src/player/`, `src/level/`
  - Tâche 2 Glitchs : `src/glitches/`
  - Tâche 3 Assets, son, UI, boss : `src/ui/`, `src/boss/`, `assets/`
- **`src/core/contract.hpp` est figé.** Ne jamais le modifier sans accord explicite de la Tâche 1.
- **Le jeu doit toujours compiler et se lancer.** Après chaque modification de code : `cmake --build build -j`. Si ça casse, réparer avant d'ajouter.
- Commits : `[ADD] changement effectué`, très bref. Branches `moteur`, `glitchs`, `ui`, fusion sur `main` quand ça compile.
- Jamais de crash sur un asset manquant : repli magenta (texture) ou cube magenta (modèle) + log.

## Build

```
cmake -B build          # première fois ou après ajout d'un .cpp
cmake --build build -j
./build/merry_crash_mass   # depuis la racine du repo
```

`build/compile_commands.json` est généré pour clangd. Les avertissements dans `build/_deps/raylib-src` sont attendus, ceux dans `src/` doivent être corrigés.

## Conventions 3D

- raylib : Y vers le haut, 1 unité = 1 mètre, main droite.
- `World::gravity` positif = vers le bas (on fait `vel.y -= gravity * dt`). Gravité inversée = valeur négative.
- `Glitch::draw()` est appelé **dans** `BeginMode3D/EndMode3D`. `bossDraw()` puis `drawHUD()` sont dessinés après, en 2D.
- Les glitchs sont activés et coupés par le joueur (touches 1-8). Le niveau `i` débloque les `i` premiers glitchs de `makeGlitches()` : l'ordre du registre est l'ordre de déblocage.
- Niveaux dans `src/level/level.cpp` (une fonction par niveau). `Kind::Floor` = indestructible, même en noclip. `Kind::Hazard` = piège qui ramène au départ. Objets mobiles : `mover()` (`Entity::period`), figés par `World::frozen`.
- Modèles en `.glb` dans `assets/models/`, légers (moins de 2 Mo chacun, quelques milliers de triangles).

## Skills du projet

- `build-run` : compiler, lancer, vérifier les logs.
- `new-glitch` : créer un glitch conforme au contrat.
- `asset-3d` : générer (Meshy) et intégrer un modèle 3D dans raylib.
