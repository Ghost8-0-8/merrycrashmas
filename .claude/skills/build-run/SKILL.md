---
name: build-run
description: Compile Merry Crash Mass (CMake + raylib) et lance le jeu pour vérifier qu'il démarre. À utiliser après toute modification de code C++, de CMakeLists.txt ou d'assets, ou quand on demande de compiler, lancer, tester le jeu.
---

# Compiler et lancer le jeu

Toujours depuis la racine du repo.

1. **Configurer** si `build/` n'existe pas ou si un `.cpp` a été ajouté ou supprimé :
   `cmake -B build`
   Le premier configure télécharge raylib 5.5 (environ 1 minute).
2. **Compiler** : `cmake --build build -j 2>&1 | grep -E "error|warning" | grep -v _deps`
   - Erreur : la corriger avant toute autre chose (règle « toujours compilable »).
   - Avertissement dans `src/` : le corriger. Ceux de `build/_deps/` (raylib) sont ignorés.
3. **Lancer quelques secondes** et lire les logs raylib :
   `timeout 5 ./build/merry_crash_mass > /tmp/mcm.log 2>&1; grep -E "WARNING|ERROR|FILEIO" /tmp/mcm.log`
   - Code de sortie 124 = le jeu tournait encore au bout de 5 s : c'est bon.
   - Autre code = crash au démarrage : lire tout le log.
   - `FILEIO: ... Failed` = asset introuvable : vérifier le chemin `assets/...` et le repli.
4. Pour voir le rendu, utiliser le skill `run` (captures d'écran).

## Windows

- Visual Studio : `cmake -B build` puis ouvrir `build/merry_crash_mass.sln`, F5. Ou `cmake --build build --config Release` : exe dans `build/Release/`.
- MinGW : `cmake -B build -G "MinGW Makefiles"` puis `cmake --build build -j`.
- L'exe est autonome et `assets/` est copié à côté : zipper son dossier pour distribuer.

## Build propre

Si CMake se comporte bizarrement (cache corrompu, changement de générateur) : supprimer `build/` puis reconfigurer.
