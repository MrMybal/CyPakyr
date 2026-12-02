---
id: assets
title: Gestion des assets et rechargement à chaud
description: Utiliser les UUID, handles typés, dépendances et budgets mémoire.
section: Manuel
parent: overview
order: 70
sourceRevision: 1
previous: streaming
next: api
---

## UUID et métadonnées {#metadata}

`AssetUuid::generateV4()` crée un UUID aléatoire. `fromNameV5(namespace, name)` en crée un reproductible ; `assetNamespace()` fournit un espace de noms fixe. Stockez des UUID dans les références des scènes pour qu'un déplacement de fichier ne change que son chemin dans le registre.

`AssetRegistry` indexe les UUID, chemins, types, catégories et dépendances. `scanMeta(vfs, root, codec)` parcourt les fichiers annexes, comme `ship.mesh.meta` pour `ship.mesh`. Le `TextMetaCodec` intégré utilise ce format texte déterministe :

```text
# cypakyr-meta 1
uuid = 886313e1-3b8a-5372-9b90-0c9aee199e5d
type = mesh
category = meshes
dependency = 6ba7b810-9dad-11d1-80b4-00c04fd430c8
prop.lod.count = 4
```

Chaque dépendance doit posséder son propre enregistrement. `dependencyOrder()` signale les dépendances manquantes et les cycles. `IMetaCodec` permet d'autres formats ; `CyKiveMetaCodec` nécessite le pont optionnel.

## Fournir un chargeur {#loaders}

Implémentez `IAssetLoader<T>` et enregistrez-le par `registerLoader<T>()`. `typeName()` doit correspondre au type du registre. `decodeOnWorker(context)` décode les données CPU et peut s'exécuter simultanément pour plusieurs assets. `finalizeOnMain(asset, context)` s'exécute dans `pollCompleted()` lorsque les dépendances sont prêtes et peut les obtenir par `context.dependency<D>(uuid)`. Placez-y les transferts GPU. `memoryCost()` indique le coût mémoire ; `onUnload()` s'exécute lorsque le gestionnaire lâche sa référence.

Construisez `AssetManager` avec des objets partagés pour le VFS, la file I/O et le registre. Appelez `loadAsync<T>(uuid, priority)`, puis régulièrement `pollCompleted()` sur le thread principal (budget par défaut : 2 ms, avec au moins une complétion traitée). Les outils peuvent utiliser `loadBlocking<T>()`.

## Handles et mémoire {#handles}

`AssetHandle<T>` combine un emplacement, une génération et un comptage de références. `state()` distingue `Loading`, `Ready`, `Failed` et `Unloaded` ; consultez `error()` en cas d'échec. `get()` renvoie un instantané partagé immuable. Celui-ci peut survivre à un rechargement ou à la destruction du gestionnaire ; le handle lui-même est invalidé lors de cette destruction.

`setBudget(category, bytes)` définit le budget d'une catégorie. Seuls les assets Ready sans référence externe par handle peuvent être évincés selon l'ordre LRU. Les dépendants résidents conservent des handles sur leurs dépendances. Les budgets souples autorisent un dépassement visible quand tout est référencé ; `hardBudgets` fait échouer le chargement avec `OutOfBudget`. Libérez les handles inutilisés et appelez `collectGarbage()` au moment adapté.

## Rechargement à chaud {#reload}

Attachez un watcher déjà configuré avec `enableHotReload()`. Les sources modifiées sont relues et décodées dans des objets temporaires, finalisées sur le thread principal puis échangées dans leurs emplacements existants. Le handle reste identique et `version()` augmente. Un échec conserve l'ancien objet fonctionnel. Les instantanés précédents restent valides.

Les rechargements réussis se propagent aux dépendants résidents par défaut (`reloadDependents`). Les fichiers `.meta` modifiés actualisent dépendances et catégories ; les métadonnées invalides, cycles et changements de type sont refusés. Une suppression de source conserve le dernier objet fonctionnel. Après un débordement du watcher, les sources résidentes sont comparées par taille et date ; relancez explicitement le scan des métadonnées si leurs événements ont été perdus.
