# CyPakyr 0.2.1 — Contrat de handoff pour les consommateurs

Destinataires : **Cyngine**, **CyTexyr**, **Cyprisme**, **CyPhonyr**, **CyGameSDK**.
État : jalons 0 → 4 terminés, 100 % des tests verts (voir [Validation.md](Validation.md)).

## 1. Intégration CMake

```cmake
find_package(CyPakyr 0.2 CONFIG REQUIRED)        # CMAKE_PREFIX_PATH=<CyPakyr>/build/install (Linux : build/install-linux)
target_link_libraries(my_target PRIVATE CyPakyr::CyPakyr)   # ou CyPakyr::Vfs / ::Packer / ::Assets
```

| Cible | À lier quand… |
| --- | --- |
| `CyPakyr::Vfs` | runtime minimal : VFS, lecture `.cypak`, `AsyncIoQueue`, `FileWatcher` (serveur headless, outil de lecture) |
| `CyPakyr::Assets` | catalogue UUID + `AssetManager` (moteur, éditeur) |
| `CyPakyr::Packer` | construction d'archives / patchs (pipeline de build, CyGameSDK) |
| `CyPakyr::CyPakyr` | tout |

* C++20, bibliothèques statiques, aucune dépendance (Threads uniquement ; `android` sur Android, `CoreServices` sur
  macOS). Rien n'est téléchargé au configure.
* Un seul en-tête suffit : `#include <cypakyr/CyPakyr.h>` (ou les en-têtes fins sous `cypakyr/`).
* Ponts optionnels, **OFF par défaut** : `-DCYPAKYR_ENABLE_CYFOLD=ON` (`CyPakyr::CyFoldBridge`, codecs de blocs
  CyFold.Fast `0x100` / CyFold.Balanced `0x101`) et `-DCYPAKYR_ENABLE_CYKIVE=ON` (`CyPakyr::CyKiveBridge`,
  `CyKiveMetaCodec`). Sans `CMAKE_PREFIX_PATH`, ils cherchent le préfixe officiel de la plateforme dans les dépôts
  frères `../CyFold` et `../CyKive` (et `../CySkalyr`, `../CySokl` pour le paquet de CyKive) : `build/install`
  (Windows), `build/install-linux` (Linux) ou `build/install-android-<abi>` ; testés contre les révisions listées
  dans [BuildManifest.md](BuildManifest.md).
* Préfixes officiels de CyPakyr : `build/install` (Windows, MSVC) et `build/install-linux` (Linux, GCC), Debug et
  Release côte à côte, sans pont ni trace, réinstallés par `python scripts/install_prefixes.py` (copie vérifiée par
  un consommateur qui demande la version exacte, puis recopiée fichier par fichier ; rien n'est supprimé).
* **Fils** : `AsyncIoQueue(vfs, executor, config)` passe tout son travail à l'`IIoExecutor` de l'hôte et ne crée
  aucun thread ; `AsyncIoQueue(vfs, config)` possède un `ThreadIoExecutor` de `workerCount` threads. Les
  surveillances de fichiers n'ont pas de thread : leurs événements arrivent par `poll()`.

## 2. Règles communes (tous les consommateurs)

* **Erreurs** : `Status` / `Result<T>` (`cypakyr/core/Status.h`), codes stables (`ErrorCode`). Pas d'exception.
  Testez `ok()` ; `value()` sur une erreur est une faute de programmation.
* **Chemins** : uniquement des `VirtualPath` (`/game/textures/hull.cytex`). Les chemins OS ne doivent jamais
  transiter par l'API runtime (seuls `LocalDirMount::create` et les outils en reçoivent).
* **Références persistantes** : toujours un `AssetUuid` (jamais un chemin) dans les scènes, matériaux, prefabs.
  UUID reproductibles à l'import : `AssetUuid::fromNameV5(AssetUuid::assetNamespace(), "/game/…")` lors de la
  première importation, puis l'UUID est conservé dans le `.meta` même si le fichier est renommé.
* **Thread principal** : `AssetManager::*` (sauf les handles, utilisables partout) ; `pollCompleted(budget)` une
  fois par frame. Les loaders décodent sur les workers et finalisent sur le thread principal.
* **Archives montées immuables** : ne jamais réécrire un `.cypak` pendant qu'il est monté (mmap ; les pages déjà
  vérifiées ne sont pas re-hachées) ; publier une nouvelle archive (écriture atomique par le `PakWriter`) puis
  remonter.
* **Intégrité** : toute plage lue d'une `.cypak` est vérifiée (hachage par page, 4 Ko par défaut) ; un
  `ChecksumMismatch` signale un support corrompu, à traiter comme une erreur d'installation.
* **Formats gelés** : `.cypak` v1 et `# cypakyr-meta 1` (voir [PakFormatSpec.md](PakFormatSpec.md)).

## 3. Cyngine (runtime / éditeur)

Ordre de démarrage recommandé :

```cpp
auto vfs = std::make_shared<cypakyr::Vfs>();
vfs->mount("/engine", PakArchiveMount::open(root / "engine.cypak").value(), MountPriorities::Base, "engine");
vfs->mount("/game",   PakArchiveMount::open(root / "base.cypak").value(),   MountPriorities::Base, "base");
for (auto& dlc : dlcs)    vfs->mount("/game", PakArchiveMount::open(dlc).value(),   MountPriorities::Dlc, ...);
for (auto& patch : patches /* ordre de version */)
    vfs->mount("/game", PakArchiveMount::open(patch).value(), MountPriorities::Patch + index, ...);
for (auto& mod : mods)    vfs->mount("/game", LocalDirMount::create(mod).value(),   MountPriorities::Mod, ...);
if (editor)               vfs->mount("/game", LocalDirMount::create(projectContent, {true}).value(),
                                     MountPriorities::DevLocal, "dev");

// L'exécuteur du moteur (fils de fond de son pool) : CyPakyr ne crée aucun thread.
auto io = std::make_shared<AsyncIoQueue>(vfs, engineIoExecutor, AsyncIoQueueConfig{.workerCount = 4});
auto registry = std::make_shared<AssetRegistry>();
registry->scanMeta(*vfs, VirtualPath::parse("/game").value(), TextMetaCodec{});
AssetManager assets(vfs, io, registry);
assets.setBudget("textures", 1536ull << 20);
assets.setBudget("meshes",    512ull << 20);
if (editor) { auto w = std::shared_ptr<IFileWatcher>(createFileWatcher()); w->watch(projectContent); assets.enableHotReload(w); }
```

* Boucle : `assets.pollCompleted(std::chrono::milliseconds(2));` puis lecture des handles.
* Arrêt : détruire l'`AssetManager` **avant** l'`AsyncIoQueue` (il annule ses lectures et attend ses callbacks),
  et l'`AsyncIoQueue` avant son exécuteur, depuis un thread qui n'est pas l'un de ceux de l'exécuteur.
* Patchs successifs : donner des priorités croissantes (`Patch`, `Patch + 1`, …) ; les tombstones d'un patch
  masquent les fichiers supprimés des couches inférieures.
* Serveur dédié : `CyPakyr::Vfs` seul suffit (pas d'AssetManager nécessaire).
* Télémétrie : `io->telemetry()` (MB/s, p50/p99, en attente) et `assets.stats()` / `assets.budgetStats()`.

## 4. CyTexyr (textures `.cytex`)

* Loader : `class TextureLoader : public IAssetLoader<Texture>` avec `typeName() == "texture"`, catégorie
  `.meta` `textures`.
  * `decodeOnWorker` : parse l'en-tête `.cytex`, prépare les données CPU ;
  * `finalizeOnMain` : upload GPU ;
  * `memoryCost` : octets **GPU** résidents (c'est ce que le budget doit refléter) ;
  * `onUnload` : libération GPU.
* **Streaming de mips / tuiles SVT** : ne chargez via l'AssetManager que l'en-tête + les petits mips ; streamez le
  reste par `io->readRange(path, {offset, size}, priority, cb, token)` :
  * placez chaque mip / page de tuiles sur un offset **multiple de 4096** dans le `.cytex` : combiné à
    l'alignement 4 Ko des blobs `.cypak`, chaque tuile est une lecture alignée (DMA / DirectStorage / mmap) ;
  * `Critical` = tuiles visibles manquantes, `High` = mip suivant, `Background` = préchargement ;
  * un `CancelToken` par « génération de caméra » : `token.cancel()` sur cut / téléportation.
* Les formats GPU déjà compressés (BCn/ASTC) doivent rester `StoredRaw` : lecture zéro-copie
  (`PakReader::mappedView`) et `ReadRange` direct. N'utilisez CyFold que pour les données qui compressent.
* Les tuiles alignées sur 4096 octets ne touchent qu'une page de hachage : vérification sans amplification de
  lecture (chaque page n'est hachée qu'une fois par montage).

## 5. Cyprisme (meshes / meshlets `.cyprisme`)

* Loader `typeName() == "mesh"`, catégorie `meshes`. Les dépendances (matériaux, textures) sont déclarées dans le
  `.meta` (`dependency = <uuid>`) : `finalizeOnMain` les récupère via `ctx.dependency<Material>(uuid)`, garanties
  `Ready`.
* **Pages de meshlets** : table de pages dans l'en-tête, pages alignées sur 4096 octets, chargées à la demande par
  `readRange` (ex. « page 17 » = `{pageTableOffset + 17 * pageSize, pageSize}`), priorité selon la distance écran.
* Les clusters partagés entre meshes (LOD communs) peuvent être stockés une seule fois : la déduplication `.cypak`
  est automatique dès que deux fichiers/blobs sont identiques.
* Hot-reload : `onAssetReloaded(uuid, status)` signale la nouvelle version ; les meshes dépendants sont rechargés
  en cascade, il reste à reconstruire côté GPU les BLAS/instances qui les référencent.

## 6. CyPhonyr (audio)

* Sons courts (SFX) : `IAssetLoader<SoundClip>` (`"sound"`, catégorie `audio`), décodés sur worker.
* Musique / ambiances longues : **ne pas** charger en entier ; ouvrir un flux qui appelle
  `io->readRange(path, {cursor, 64 KiB}, IoPriority::High, …)` en double-buffer, `Critical` si le buffer de lecture
  est presque vide. Annuler (`CancelToken`) au changement de piste.
* Les banques compressées (Ogg/Opus…) restent `StoredRaw` (déjà compressées) ; les tables de métadonnées peuvent
  utiliser CyFold.
* Les callbacks I/O tournent sur des workers : ne jamais appeler l'API audio temps réel depuis ce callback, poussez
  les blocs dans la file lock-free de CyPhonyr.

## 7. CyGameSDK (outils, pipeline, éditeur)

* **Import** : générer un `.meta` par asset (`TextMetaCodec`, déterministe, diff-friendly) avec un UUID stable
  (v5 à la première importation, conservé ensuite) ; `AssetRegistry::rename(uuid, newPath)` lors d'un déplacement
  — aucune référence ne casse.
* **Validation du graphe** : `registry.findCycles()` et `registry.dependencyOrder(uuid)` avant le packaging ;
  `scanMeta` signale les `.meta` orphelins ou invalides.
* **Packaging** :
  ```cpp
  PakWriter base;                       // déterministe : même contenu => mêmes octets (cache CDN, signature)
  base.addDirectory(cookedDir, "");     // noms non portables refusés explicitement
  base.writeToFile("base.cypak");       // écriture atomique (tmp + rename)
  ```
  Patch incrémental depuis la version publiée :
  ```cpp
  PakWriter next; next.addDirectory(cookedDirV12);
  next.makePatchAgainst({PakReader::open("base.cypak").value(), PakReader::open("patch_1_1.cypak").value()});
  next.writeToFile("patch_1_2.cypak");  // fichiers modifiés/ajoutés + tombstones
  ```
* **CLI** (`-DCYPAKYR_BUILD_CLI=ON`) : `cypakyr_cli pack|patch|unpack|list|verify|diff|info` (testé par `CliSmoke`).
  `unpack` passe par un `LocalDirMount` en écriture : une archive hostile ne peut rien écrire hors du dossier cible.
* **Éditeur** : monter le dossier projet en `DevLocal` (priorité 1000) : les fichiers sauvegardés priment sur les
  `.cypak` et sont rechargés à chaud (`createFileWatcher()` + `enableHotReload`).
* Compression : avec `CYPAKYR_ENABLE_CYFOLD=ON`, `registerCyFoldCompressors(registry)` puis
  `PakWriteOptions{.defaultCompressorId = CyFoldCodecIds::Balanced, .compressors = registry}` ; le runtime doit
  enregistrer les mêmes codecs dans `PakOpenOptions::compressors`.

## 8. Limites connues / points d'attention

| Sujet | État |
| --- | --- |
| Backend `fsevents` (macOS) | écrit, **non compilé ni exécuté ici** (pas de machine macOS) — à valider sur macOS |
| Android | NDK r27, arm64-v8a, `-Werror` ; 5 suites + APK de test `AndroidApkMount` (vrai `AAssetManager`, `.cypak` lue en place dans l'APK) verts sur Meta Quest 3 (Android 14) |
| Clang Linux (hors Android) | validé avec le Clang 23.1.7 de Cyngine sous WSL (Ubuntu 24.04, `scripts/validate_cyngine.py --wsl`) ; pas encore sur une machine Linux native |
| Hot-reload des dépendants | rechargés en cascade (`reloadDependents`, défaut ON) |
| Débordement des watchers | événement `Overflow` ⇒ rescan par empreinte des sources (assets) ; les `.meta` ne sont pas rescannés sur overflow (relancer `scanMeta`) |
| Écritures asynchrones | `AsyncIoQueue::writeFile` (écriture complète atomique, pas d'écriture partielle par plage) |

## 9. Contacts de code
Interfaces publiques : `include/cypakyr/` · Exemples : `examples/` · Tests de référence par sujet : `tests/*Regression.cpp`.
