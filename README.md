# Merry Crash Mass

Jeu 3D réalisé pour la Game Jam de Noël d'Epitech. Thème : "Merry Crash Mass" (crash).

## Concept

Tu joues un lutin stagiaire dans l'usine du Père Noël, la nuit du 24. Le serveur central qui gère les listes, les stocks et la physique du traîneau plante petit à petit. Toutes les 20 secondes, un nouveau bug apparaît dans le monde.

Le principe : on ne répare pas les bugs, on les utilise.

- Gravité inversée : on marche au plafond pour atteindre la cheminée.
- Clipping : on traverse les murs, cadeau en main.
- Rennes dupliqués : ils servent de plateformes ou d'obstacles.
- Textures qui disparaissent : on joue à l'aveugle, mais les plateformes cachées apparaissent.

La difficulté vient de la combinaison des glitchs.

## Structure d'une partie

- Un seul niveau : l'atelier du Père Noël.
- Un compte à rebours avant le crash total.
- Une jauge de stabilité qui monte à chaque cadeau livré : 6 cheminées, une seule livraison par cheminée, il en faut 5. Deux sont accessibles normalement, les quatre autres demandent chacune un bug.
- Un panneau à droite liste les bugs du serveur et ceux qui sont actifs.
- Boss final : un écran bleu de Noël. Pour gagner, il faut provoquer volontairement le pire bug possible.

## Équipe et répartition

| Tâche | Contenu | Dossiers |
|---|---|---|
| 1 Moteur | Fenêtre, boucle, lutin, collisions, niveau, écrans titre, victoire, défaite | `CMakeLists.txt`, `src/main.cpp`, `src/core/`, `src/player/`, `src/level/` |
| 2 Glitchs | Modules de bugs indépendants | `src/glitches/` |
| 3 Assets, son, UI, boss | Modèles 3D, textures, sons, HUD, écran bleu final | `src/ui/`, `src/boss/`, `assets/` |

Règle d'or : chacun ne modifie que ses dossiers.

## Planning

- Lundi avant 14h : tout compile, le lutin bouge, un glitch marche, un son joue.
- Lundi soir : jeu jouable de bout en bout, même moche.
- Mardi matin : polish, boss, équilibrage.
- Mardi 14h : gel du code, builds Linux et Windows testés.
- Mardi 16h : fin de la jam.

## Contrôles

| Action | Touche |
|---|---|
| Se déplacer | ZQSD (WASD en QWERTY) ou flèches |
| Caméra | Souris |
| Sauter | Espace |
| Ramasser / livrer un cadeau | E |
| Commencer / rejouer | Entrée |
| Quitter | Échap |

## Lancer le jeu

Voir `TECH.md`.

## Travailler avec Claude

Le repo est configuré pour Claude Code (`CLAUDE.md`, `.claude/`). Voir la section « Claude Code » de `TECH.md`.
