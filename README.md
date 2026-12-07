# Merry Crash Mass

Jeu 3D réalisé pour la Game Jam de Noël d'Epitech. Thème : "Merry Crash Mass" (crash).

## Concept

Tu joues un lutin stagiaire dans l'usine du Père Noël, la nuit du 24. Le serveur central qui gère les listes, les stocks et la physique du traîneau plante petit à petit. À chaque pièce terminée, il plante un peu plus et un nouveau bug apparaît, que tu peux déclencher quand tu veux.

Le principe : on ne répare pas les bugs, on les utilise.

- Gravité inversée : on marche au plafond pour atteindre la cheminée.
- Clipping : on traverse les murs, cadeau en main.
- Rennes dupliqués : ils servent de plateformes ou d'obstacles.
- Textures qui disparaissent : on joue à l'aveugle, mais les plateformes cachées apparaissent.
- Retour en arrière : le lutin revient 3 secondes en arrière, en gardant son cadeau.
- Monde qui boucle : sortir par un mur fait revenir par celui d'en face, tomber fait retomber du plafond.
- Lutin miniature : il passe dans les conduits, mais saute moins haut.
- Tout se fige : presses, lasers et plateformes s'arrêtent.

La difficulté monte en crescendo : chaque niveau exige le nouveau bug, puis des combinaisons avec les précédents. Une fois les 8 bugs appris, le mode histoire les met tous à l'épreuve en même temps, comme des chambres de test.

## Structure d'une partie

- 9 niveaux de tutoriel (0 à 8), puis 4 niveaux du mode histoire, une pièce de l'usine chacun. Dans chaque pièce, il faut livrer un cadeau dans chaque cheminée (une livraison par cheminée) avant la fin du chrono du niveau.

  | Niveau | Bug débloqué | Ce qu'il faut faire |
  |---|---|---|
  | 0 Premier jour | aucun | apprendre : ramasser, sauter, livrer |
  | 1 Le premier plantage | 1 Gravité inversée | cheminée au plafond, mur à franchir par le plafond, pilier où retomber |
  | 2 Fuite de mémoire | 2 Clipping | réserve fermée, salle suspendue et baies serveur indestructibles (gravité + clipping) |
  | 3 Rennes en double | 3 Rennes dupliqués | gouffre à franchir sur un pont de rennes, puis gravité ou clipping de l'autre côté |
  | 4 Écran noir | 4 Textures perdues | chemins invisibles au-dessus du vide, au sol et au plafond, combinés avec tous les autres bugs |
  | 5 Désynchronisation | 5 Retour en arrière | cadeaux au fond d'une cave sans sortie : y sauter, prendre un cadeau, revenir 3 s en arrière ; cheminées flottant au-dessus du vide |
  | 6 Hors limites | 6 Monde qui boucle | sortir par un mur pour revenir par l'autre ; tomber dans le gouffre pour retomber du plafond sur un pilier ; noclip + boucle vers un compartiment fermé |
  | 7 Mise à l'échelle | 7 Lutin miniature | conduit au ras du sol ; armoire serveur ouverte en hauteur (rennes + miniature, retour en arrière pour ressortir) ; coin fermé (miniature au plafond) |
  | 8 Interblocage | 8 Tout se fige | couloir de presses, île balayée par un laser, ascenseur : figer le temps au bon moment |

- Mode histoire (après le niveau 8) : les 8 bugs sont disponibles, chaque cheminée en demande deux ou trois à la fois, et la surchauffe oblige à les allumer dans le bon ordre.

  | Histoire | Ce qu'il faut faire |
  |---|---|
  | 1 Recette | réserve sans sol (clipping + textures) ; salle suspendue sous le plafond (gravité + clipping) ; bloc sous un trou du plafond (rennes + marche invisible) |
  | 2 Régression | chambre forte sous un trou du plafond : sortir par le haut, revenir par le sol, dedans (gravité + boucle) ; puits sous une grille (miniature, puis retour en arrière) ; ouverture en hauteur qui boucle dans un compartiment fermé (rennes + boucle) |
  | 3 Montée en charge | conduit derrière un broyeur (figer + miniature) ; salle noire par un conduit sous le plafond, dalle invisible (gravité + miniature + textures) ; salle suspendue dans une halle balayée par des lasers (figer + gravité + clipping) |
  | 4 Mise en production | pare-feu derrière le mur opposé, deux presses (clipping + boucle + figer deux fois) ; grenier en haut d'un escalier de rennes (rennes + miniature + retour en arrière) ; île invisible au-dessus d'un gouffre, cheminée accrochée dessous (gravité + boucle + textures) |

- Les bugs débloqués s'activent et se coupent à volonté (touches 1 à 8) ; un panneau à droite montre lesquels sont actifs.
- Surchauffe : un bug seul est gratuit, mais chaque bug cumulé fait chauffer le serveur (jauge « charge serveur »). À 100 %, tous les bugs sont coupés et on repart du départ : on jongle entre les bugs au lieu de tout laisser allumé.
- Tomber dans un trou ou toucher un piège (presse, laser) ramène au départ du niveau. Chrono écoulé : on recommence le niveau.
- La jauge de stabilité suit la progression sur l'ensemble des niveaux.
- Menu principal (continuer, nouvelle partie, choix d'un niveau déjà atteint, paramètres, aide), menu pause, paramètres sauvegardés (sensibilité, inversion Y, champ de vision, volumes, plein écran, FPS).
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
| Activer / couper un bug débloqué | 1 à 8 |
| Recommencer le niveau | R |
| Pause | Échap ou P |
| Plein écran | F11 |
| Mode jury (soutenance) : tous les niveaux ouverts, F5 termine le niveau | F9 |
| Menus | flèches / ZQSD ou souris, Entrée pour valider, Échap pour revenir |

## Lancer le jeu

Voir `TECH.md`.

## Travailler avec Claude

Le repo est configuré pour Claude Code (`CLAUDE.md`, `.claude/`). Voir la section « Claude Code » de `TECH.md`.
