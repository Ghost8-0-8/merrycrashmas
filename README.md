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

La difficulté monte en crescendo : chaque niveau exige le nouveau bug, puis des combinaisons avec les précédents. Une fois les 8 bugs appris, le mode histoire les met tous à l'épreuve en même temps, comme des chambres de test. Une finale contre l'écran bleu du serveur central clôt la partie.

## Structure d'une partie

- 9 niveaux de tutoriel (0 à 8), puis la finale et le boss SANTA.EXE ; le mode histoire (4 niveaux) se débloque ensuite en bonus. Une pièce de l'usine par niveau. Dans chaque pièce, il faut livrer un cadeau dans chaque cheminée (une livraison par cheminée) avant la fin du chrono du niveau.

  | Niveau | Bug débloqué | Ce qu'il faut faire |
  |---|---|---|
  | 0 Premier jour | aucun | départ dehors, dans le village (le chrono démarre à l'entrée de l'atelier) ; apprendre : ramasser, sauter, livrer |
  | 1 Le premier plantage | 1 Gravité inversée | cheminée au plafond, mur à franchir par le plafond, pilier où retomber |
  | 2 Fuite de mémoire | 2 Clipping | réserve fermée en bois ; salle suspendue (gravité + clipping) ; bunker en brique au toit en bois, en haut d'un escalier de caisses (clipping pour tomber dedans) |
  | 3 Rennes en double | 3 Rennes dupliqués | gouffre à franchir sur un pont de rennes ; pilier à gravir par un escalier de rennes ; réserve fermée de l'autre côté (clipping) |
  | 4 Écran noir | 4 Textures perdues | chemin invisible au-dessus du gouffre, signalé par des sucres d'orge ; chemin invisible au plafond (gravité + textures) ; corniche par l'escalier de rennes de l'autre rive |
  | 5 Désynchronisation | 5 Retour en arrière | cadeaux au fond d'une cave sans sortie : y sauter, prendre un cadeau, revenir 3 s en arrière ; cheminées flottant au-dessus du vide |
  | 6 Hors limites | 6 Monde qui boucle | sortir par un mur pour revenir par l'autre ; tomber dans le gouffre pour retomber du plafond sur un pilier ; noclip + boucle vers un compartiment fermé |
  | 7 Mise à l'échelle | 7 Lutin miniature | conduit au ras du sol ; armoire serveur ouverte en hauteur (rennes + miniature, retour en arrière pour ressortir) ; coin fermé (miniature au plafond) |
  | 8 Interblocage | 8 Tout se fige | couloir de presses, île balayée par un laser, ascenseur, tunnel au tapis roulant trop rapide : figer le temps au bon moment |

- Mode histoire (bonus, débloqué en terminant la finale) : les 8 bugs sont disponibles, chaque cheminée en demande deux ou trois à la fois, et la surchauffe oblige à les allumer dans le bon ordre.

  | Histoire | Ce qu'il faut faire |
  |---|---|
  | 1 Recette | réserve sans sol (clipping + textures) ; salle suspendue sous le plafond (gravité + clipping) ; bloc sous un trou du plafond (rennes + marche invisible) ; pilier fermé par une cage en bois, sous un trou du plafond (ressort, Espace maintenu, + clipping) |
  | 2 Régression | chambre forte sous un trou du plafond : sortir par le haut, revenir par le sol, dedans (gravité + boucle) ; puits sous une grille (miniature, puis retour en arrière) ; ouverture en hauteur qui boucle dans un compartiment fermé (rennes + boucle) |
  | 3 Montée en charge | conduit derrière un broyeur (figer + miniature) ; salle noire par un conduit sous le plafond, dalle invisible (gravité + miniature + textures) ; salle suspendue dans une halle balayée par des lasers (figer + gravité + clipping) |
  | 4 Mise en production | pare-feu derrière le mur opposé, deux presses (clipping + boucle + figer deux fois) ; grenier en haut d'un escalier de rennes (rennes + miniature + retour en arrière) ; île invisible au-dessus d'un gouffre, cheminée accrochée dessous (gravité + boucle + textures) |

- Finale « Écran bleu » (après le niveau 8) : la salle du serveur central, un écran bleu géant au mur. Trois cheminées à deux bugs : le cœur du serveur dans une cage de verre (gravité + clipping), la pile qui déborde dans un compartiment fermé (miniature + boucle), le pare-feu sur une corniche derrière une presse (rennes + figer). Une fois tout livré, phase 2 : il faut provoquer volontairement le pire bug possible. Plusieurs bugs allumés à la fois font monter la surchauffe deux fois plus vite, et à 100 % le serveur plante pour de bon : c'est gagné.

- Au début de chaque niveau, un plan d'ensemble montre toute la pièce et ses cheminées, puis la caméra rejoint le lutin (bouger l'écourte). La pièce est vue en coupe, comme une maison de poupée : le mur côté caméra s'efface.
- Les bugs débloqués s'activent et se coupent à volonté (touches 1 à 8) ; un panneau compact à droite montre lesquels sont actifs, et un message au centre de l'écran confirme chaque bug allumé ou coupé.
- Surchauffe : un bug seul est gratuit, mais chaque bug cumulé fait chauffer le serveur (jauge au-dessus du lutin et dans le panneau). À 100 %, tous les bugs sont coupés et on repart du départ : on jongle entre les bugs au lieu de tout laisser allumé.
- Tomber dans un trou ou toucher un piège (presse, laser) ramène au départ du niveau et compte un plantage. Chrono écoulé : « Continuer » rend 60 s en gardant les livraisons, ou on réessaie le niveau.
- Étoiles : jusqu'à 3 par niveau (niveau fini, temps objectif tenu, aucun plantage). Fin de niveau sur un écran bleu avec le bilan ; « Rejouer » pour battre son record. Meilleur temps et étoiles sont sauvegardés et affichés dans « Choisir un niveau ».
- Fantôme du record : une silhouette dorée rejoue ta meilleure partie du niveau en même temps que toi, avec son temps sous les étoiles. Il est sauvegardé avec le record (pas en mode jury, où il ne vaut que pour la session).
- Transitions : lancer un niveau, recommencer ou revenir au menu passe par un glitch d'écran et une carte de chargement façon démarrage de serveur (fondu au noir si les flashs sont coupés). Au départ du niveau et après un plantage, le lutin regarde vers la suite du niveau.
- Indices : après un moment sans livraison (25 s dans le tutoriel, 60 s dans le mode histoire), l'indice de la cheminée la plus proche s'affiche en bas de l'écran ; il est aussi disponible à tout moment dans le menu pause.
- Ressorts et tapis roulants : un ressort renvoie le lutin en l'air (plus haut si Espace est maintenu), un tapis roulant l'emporte et lui laisse son élan quand il saute. « Tout se fige » arrête les deux.
- Lutins de l'atelier : dans chaque pièce, un ou deux lutins collègues regardent le lutin et lui parlent dans une bulle quand il s'approche (blagues de serveur et coups de pouce sur le bug du niveau).
- Fichiers corrompus : un fichier caché par niveau, du niveau 1 à la finale, hors des objectifs, qu'on n'atteint qu'en détournant un bug. Il se ramasse au contact, mais il retourne à sa place en cas de plantage et ne compte qu'une fois le niveau terminé. Affichés en jeu (en bas à gauche), sur l'écran de fin de niveau, dans « Choisir un niveau » (icône par niveau et total) et sur l'écran de victoire, et sauvegardés.
- La jauge de stabilité suit la progression sur l'ensemble des niveaux.
- Menu principal (continuer, nouvelle partie, choix d'un niveau déjà atteint, paramètres, aide, crédits), menu pause (indice, recommencer), paramètres sauvegardés (sensibilité, inversion Y, champ de vision, volumes, plein écran, FPS, éclairage, secousses, flashs et clignotements, fantôme du record).
- Victoire : bilan de la tournée (étoiles, temps total des records, rang de « Stagiaire » à « Père Noël du code »).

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
| Zoom de la caméra | Molette |
| Replacer la caméra derrière le lutin | Clic droit (ou clic molette) |
| Sauter | Espace |
| Ramasser / livrer un cadeau | E |
| Activer / couper un bug débloqué | 1 à 8 |
| Recommencer le niveau | R maintenu |
| Pause (indice, recommencer) | Échap ou P |
| Plein écran | F11 |
| Mode jury (soutenance) : tous les niveaux ouverts, F5 termine le niveau, rien n'est sauvegardé | F9 |
| Test : combat contre SANTA.EXE directement | F8 |
| Menus | flèches / ZQSD ou souris, Entrée ou Espace pour valider, Échap pour revenir |

## Lancer le jeu

Voir `TECH.md` (Windows et Linux).

## Travailler avec Claude

Le repo est configuré pour Claude Code (`CLAUDE.md`, `.claude/`). Voir la section « Claude Code » de `TECH.md`.
