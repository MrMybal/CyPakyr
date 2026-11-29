# Asset Manager, UUID et dépendances

## `AssetUuid` (128 bits)
* `generateV4()` — aléatoire (entropie OS) ; `fromNameV5(namespace, name)` — déterministe (SHA-1, RFC 4122/9562).
  `AssetUuid::assetNamespace()` est figé : `fromNameV5(assetNamespace(), "/game/ship.cyprisme")` donne le même UUID
  sur toutes les machines (import reproductible).
* Format texte `xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx` (parse insensible à la casse, accolades acceptées).
* Les scènes (`CyOrbe`/`CyKive`) référencent **uniquement des UUID** : renommer ou déplacer un fichier ne modifie que
  `AssetRegistry` (`rename`), jamais les références.

## Métadonnées `.meta`
`ship.cyprisme.meta` décrit `ship.cyprisme`. Codec texte intégré (`TextMetaCodec`, déterministe) :

```text
# cypakyr-meta 1
uuid = 886313e1-3b8a-5372-9b90-0c9aee199e5d
type = mesh
category = meshes
dependency = 6ba7b810-9dad-11d1-80b4-00c04fd430c8
prop.lod.count = 4
```

Interface `IMetaCodec` pluggable ; `CyPakyr::CyKiveBridge` (`CYPAKYR_ENABLE_CYKIVE=ON`) fournit `CyKiveMetaCodec`
(binaire compact, mêmes règles). `AssetRegistry::scanMeta(vfs, root, codec)` enregistre tous les `.meta` d'un
arbre et rapporte ceux qui sont invalides ou orphelins.

## `AssetRegistry`
Index thread-safe UUID ↔ chemin virtuel ↔ type ↔ catégorie ↔ dépendances.
`dependencyOrder(uuid)` (ordre de chargement, `DependencyCycle` avec le cycle en clair, `NotFound` pour une
dépendance pendante), `findCycles()` (composantes fortement connexes, Tarjan), `dependentsOf(uuid)`.

## `IAssetLoader<T>` (fourni par chaque moteur)

| Méthode | Thread | Rôle |
| --- | --- | --- |
| `typeName()` | — | doit correspondre au `type` du registre (`"texture"`, `"mesh"`, `"sound"`…) |
| `decodeOnWorker(ctx)` | worker I/O (concurrent) | octets → objet CPU |
| `finalizeOnMain(asset, ctx)` | principal, dans `pollCompleted` | upload GPU, liaison ; **toutes les dépendances sont Ready** (`ctx.dependency<D>(uuid)`) |
| `onUnload(uuid, asset)` | principal | le manager lâche sa référence (éviction, remplacement par hot-reload) |
| `memoryCost(asset, sourceBytes)` | — | coût imputé au budget de la catégorie |

CyPakyr ne décode **aucun** format : CyTexyr, Cyprisme, CyPhonyr… enregistrent leur loader.

## `AssetHandle<T>`
* Générationnel : `{index de slot, génération}` (`id()` sur 64 bits). Les slots sont recyclés après éviction avec
  une génération incrémentée ; un handle détecte toujours s'il désigne encore « son » asset (`isValid()`).
* Comptage de références atomique (copie/déplacement depuis n'importe quel thread).
* `get()` renvoie un instantané `shared_ptr<const T>` (sûr pendant un hot-reload ou après destruction du manager).
* `state()` : `Loading`, `Ready`, `Failed` (+ `error()`), `Unloaded`. `version()` compte les hot-reloads.
* Une erreur (UUID inconnu, pas de loader, type incompatible, cycle) donne un handle **valide en état Failed** avec
  le code d'erreur — jamais un handle nul silencieux.

## Pipeline de chargement

```text
loadAsync<T>(uuid) ─► détection de cycles (registre) ─► loadAsync récursif des dépendances
  ─► AsyncIoQueue.readFile(priorité) ─► decodeOnWorker
  ─► pollCompleted(budget) : attend que toutes les dépendances soient Ready (ou échoue en DependencyFailed)
  ─► finalizeOnMain ─► Ready ─► imputation budget ─► éviction LRU si dépassement
```

`pollCompleted(budget)` respecte un budget de temps (2 ms par défaut, au moins un élément traité) : zéro freeze.
Un même UUID n'est chargé qu'une fois (dé-duplication des requêtes). `loadBlocking<T>` existe pour les outils.

## Budgets mémoire et éviction LRU sûre
* `setBudget(category, bytes)` ; `budgetStats()` (utilisé, pic, nombre d'assets, évictions).
* Seuls les assets **Ready avec `refCount == 0`** sont évictables, du moins récemment utilisé au plus récent.
  Seuls les slots de la catégorie en dépassement sont examinés (index par catégorie, tri LRU unique par passe :
  O(m log m) pour m assets résidents de la catégorie).
* Un asset chargé détient des handles sur ses dépendances : une dépendance n'est jamais évincée tant qu'un
  dépendant résident l'utilise ; libérer le dépendant rend la chaîne évictable (`collectGarbage()`).
* Budget souple (défaut) : si tout est référencé, le dépassement est toléré et visible dans les stats.
  Budget dur (`AssetManagerConfig::hardBudgets`) : l'asset qui ne tient pas passe en `Failed(OutOfBudget)`.

## Arrêt
Le destructeur annule les lectures en vol, attend les callbacks, appelle `onUnload` pour chaque asset résident et
invalide tous les handles restants (`isValid() == false`, les instantanés `get()` déjà pris restent utilisables).
