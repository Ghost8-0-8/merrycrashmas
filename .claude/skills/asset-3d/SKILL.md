---
name: asset-3d
description: Produit et intègre un asset 3D (modèle, texture, personnage animé) pour Merry Crash Mass : génération avec Meshy, export glb léger, rangement dans assets/, chargement raylib avec repli. À utiliser pour tout modèle 3D, personnage, décor, cadeau, renne, lutin ou texture du jeu.
---

# Asset 3D : de la génération au jeu

Dossier de la Tâche 3 : `assets/` (et le chargement dans `src/ui/`).

## 1. Générer

Utiliser le skill Meshy `meshy-3d-agent:meshy-3d-generation` (texte vers 3D, image vers 3D, texture, rig, animation).
- Style commun pour tout le jeu : **low poly, couleurs vives de Noël, style jouet**. Le reprendre dans chaque prompt pour garder une cohérence.
- Demander un modèle **léger** (low poly / polycount réduit) : objectif moins de 5 000 triangles pour un accessoire, moins de 15 000 pour un personnage.
- Personnages animés (lutin, renne) : rig + animations (idle, marche, saut) dans le même `.glb`.
- Format d'export : **`.glb`** (glTF binaire, textures incluses). raylib lit aussi `.obj`, `.iqm`, `.m3d`, `.vox`, mais glb est le seul qui garde textures et animations dans un seul fichier.

## 2. Ranger

```
assets/models/<nom>.glb       modèles
assets/textures/<nom>.png     textures séparées (PNG, 512 ou 1024 px max)
assets/sounds/<nom>.wav|.ogg  sons
```
Noms en snake_case ASCII. Chaque fichier sous 2 Mo, le dossier `assets/` sous quelques dizaines de Mo au total. Si c'est trop lourd : réduire le polycount ou la taille des textures avant de commiter.

## 3. Charger dans raylib (avec repli, jamais de crash)

```cpp
Model loadModelOrFallback(const char* path)
{
    if (FileExists(path)) {
        Model m = LoadModel(path);
        if (m.meshCount > 0) return m;
    }
    TraceLog(LOG_WARNING, "Asset manquant : %s", path);
    Model cube = LoadModelFromMesh(GenMeshCube(1.f, 1.f, 1.f));
    cube.materials[0].maps[MATERIAL_MAP_DIFFUSE].color = MAGENTA;
    return cube;
}
```

- Animations : `int n; ModelAnimation* anims = LoadModelAnimations(path, &n);` puis `UpdateModelAnimation(model, anims[i], frame);` chaque frame. Libérer avec `UnloadModelAnimations(anims, n)`.
- Charger une seule fois au démarrage (`loadAssets()`), jamais dans la boucle. `UnloadModel` dans `unloadAssets()`.
- Échelle : 1 unité = 1 mètre, Y vers le haut. Si un modèle arrive mal orienté ou à la mauvaise taille, corriger au dessin (`DrawModelEx` avec rotation et échelle) plutôt que de le régénérer.
- Le glitch « textures qui disparaissent » (`World::texturesVisible == false`) : dessiner en `DrawModelWires` ou en couleur unie.

## 4. Vérifier

Compiler et lancer (skill `build-run`), puis vérifier qu'aucun `FILEIO: ... Failed` n'apparaît dans les logs.
