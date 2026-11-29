# CyPakyr — Plan d'Architecture & Spécification Complète

> **Document de référence & brief d'implémentation** destiné à guider le développement complet de **CyPakyr** (Gestionnaire de Fichiers, VFS, Archives `.cypak`, Streaming I/O Asynchrone, Catalogue d'Assets UUID & Hot-Reload de **Cyngine**), **100 % standalone de base** et aligné sur les standards de **`CyDSP`** et **`CyKive`**.

---

## 1. Vision & Positionnement dans l'écosystème Cyngine

**CyPakyr** est le système nerveux des données et fichiers de **Cyngine** — une librairie **C++20 standalone (licence MIT, zéro dépendance tierce obligatoire)** utilisable aussi bien dans un jeu 3D complet que dans un serveur dédié headless, `CyGameSDK`, `CyDAW` ou `CyTools`.

* **Responsabilité stricte & découplée** :
  * **Fait** : VFS multi-montages (dossiers dev, archives `.cypak`, patchs/DLC/mods prioritaires, Android APK), format d'archive `.cypak` (déduplication XXH64, alignement 4 KB DMA/mmap, patchs incrémentaux), I/O asynchrone prioritaire avec lecture par plages (`ReadRange`), Asset Manager par **UUID 128-bit**, graphe de dépendances, budgets mémoire LRU, et **Hot-Reload temps réel** (`FileWatcher`).
  * **Ne fait PAS** : aucun décodage spécifique de textures (`CyTexyr`), meshes (`Cyprisme`), audio (`CyPhonyr`) ou scènes (`CyOrbe`). Chaque moteur enregistre simplement son `IAssetLoader` typé dans `CyPakyr` !
* **Indépendance de `CyFold` & `CyKive`** :
  * `CyPakyr` compile, compresse/stocke (`StoredRaw` intégré + interface pluggable `IPakCompressor`), lit ses `.meta` (codec texte léger autonome + interface `IMetaCodec`) et passe 100 % de ses tests **immédiatement** sans attendre `CyFold` ni `CyKive`.
  * Les ponts optionnels `CyPakyr::CyFoldBridge` (`CyFold`) et `CyPakyr::CyKiveBridge` (`CyKive`) restent désactivés par défaut (`OFF`) jusqu'à finalisation de ceux-ci.

---

## 2. Standards d'ingénierie (alignés sur `CyDSP` & `CyKive`)

* **Langage & Build** : CMake **3.24+**, **C++20**, bibliothèques statiques portables exportées via `find_package(CyPakyr CONFIG REQUIRED)`.
* **Plateformes cibles** : Windows x64, Linux x64, macOS (ARM64/x64), Android ARM64 (`AAssetManager`).
* **Zéro dépendance externe** dans tout `CyPakyr` (C++20 pur + APIs OS minimales isolées dans `src/platform/`, zéro téléchargement réseau au configure CMake).
* **Déterminisme des archives `.cypak`** : un même ensemble de fichiers source produit toujours **exactement le même `.cypak` bit-à-bit** (entrées triées canoniquement par chemin virtuel normalisé `/`, zéro timestamp non déterministe par défaut).
* **Sécurité & Anti-Corruption** : protection contre le *Path Traversal* (`../` interdit dans le VFS), vérification de bornes stricte à l'ouverture des `.cypak`, checksums **XXH64** par entrée et sur l'index.
* **Validation opt-in** : `CYPAKYR_BUILD_TESTS`, `CYPAKYR_BUILD_MEASUREMENTS`, `CYPAKYR_SANITIZE_ADDRESS` (OFF par défaut).
* **Licence** : MIT, Copyright © 2026 MrMybal CyberAlien.

---

## 3. Architecture des Cibles CMake & Arborescence

### 3.1 Cibles exportées
| Cible CMake | Rôle | Dépendances |
| --- | --- | --- |
| `CyPakyr::Vfs` | Chemins virtuels normalisés, VFS multi-montages (`LocalDir`, `PakArchive`, `Memory`, `AndroidApk`), lecture `.cypak`, `AsyncIoQueue` (priorités, annulation, `ReadRange`), `FileWatcher` OS. | Aucune (STL C++20 + OS) |
| `CyPakyr::Assets` | `AssetUuid` 128-bit, `AssetHandle<T>` générationnel, `AssetRegistry`, `AssetManager` async, graphe de dépendances, budgets mémoire LRU, Hot-Reload atomique, `.meta` autonome + `IMetaCodec`. | `CyPakyr::Vfs` |
| `CyPakyr::Packer` | Construction déterministe d'archives `.cypak`, déduplication XXH64, alignement 4 KB, génération de **Patch Paks incrémentaux**, vérification & diff. | `CyPakyr::Vfs` |
| `CyPakyr::CyPakyr` | Cible complète regroupant `Vfs` + `Assets` + `Packer`. | — |
| `cypakyr_cli` *(opt-in)* | Outil CLI : `pack`, `patch`, `unpack`, `list`, `verify`, `diff`. | `CyPakyr::CyPakyr` |

### 3.2 Arborescence du dépôt
```text
CyPakyr/
├── CMakeLists.txt
├── CMakePresets.json
├── LICENSE
├── README.md
├── README.fr.md
├── VERSION.md
├── .clang-format
├── .gitignore
├── cmake/
│   ├── CyPakyrConfig.cmake.in
│   └── toolchains/
├── docs/
│   ├── Architecture.md
│   ├── VfsAndMountPriorities.md       # Montages, DLC/Mods, Path safety, Android APK
│   ├── PakFormatSpec.md               # Format .cypak, déduplication, alignement 4 KB, Patch Paks
│   ├── AsyncStreamingAndHotReload.md  # AsyncIoQueue, ReadRange, FileWatcher, swap atomique
│   ├── AssetManagerAndUuid.md         # UUID 128-bit, dépendances, budgets LRU, IAssetLoader
│   ├── ConsumerHandoff.md             # Contrat prêt pour Cyngine, CyTexyr, Cyprisme, CyPhonyr, CyGameSDK
│   └── Validation.md
├── include/
│   └── cypakyr/
│       ├── CyPakyr.h                  # Umbrella header
│       ├── core/
│       │   ├── Hash.h                 # XXH64 déterministe & PathHash64
│       │   ├── Status.h               # ErrorCode, Result<T>
│       │   ├── Types.h                # VirtualPath, ByteRange, IoPriority, MountPriority
│       │   ├── Uuid.h                 # AssetUuid 128-bit (v4, v5 déterministe, string parse/format)
│       │   └── Version.h
│       ├── vfs/
│       │   ├── VirtualPath.h          # Normalisation stricte `/mount/path`, blocage `../`
│       │   ├── MountPoint.h           # Interface IMount (LocalDir, PakArchive, Memory, AndroidApk)
│       │   ├── Vfs.h                  # Montage/démontage dynamique, résolution par priorité, listing
│       │   └── FileWatcher.h          # Surveillance OS temps réel + debounce + MockFileWatcher
│       ├── pak/
│       │   ├── PakFormat.h            # En-tête .cypak, Table d'entrées, Tombstones (patchs)
│       │   ├── PakCompressor.h        # Interface IPakCompressor (StoredRaw intégré; futur CyFold)
│       │   ├── PakReader.h            # Lecture O(log N), mmap optionnel, ReadRange par bloc
│       │   └── PakWriter.h            # Packing déterministe, déduplication XXH64, Patch Pak builder
│       ├── io/
│       │   ├── CancelToken.h          # Annulation thread-safe des requêtes en vol
│       │   ├── AsyncIoQueue.h         # File prioritaire (4 niveaux), ReadFile / ReadRange async
│       │   └── IoTelemetry.h          # Débit MB/s, latence p99, requêtes en attente
│       └── assets/
│           ├── AssetHandle.h          # AssetHandle<T> générationnel + ref-counting atomique
│           ├── AssetLoader.h          # Interface IAssetLoader<T> (loadAsync, unload, hotReload)
│           ├── AssetMeta.h            # Métadonnées .meta autonomes + interface IMetaCodec (futur CyKive)
│           ├── AssetRegistry.h        # Index UUID <-> VirtualPath <-> Type <-> Dépendances
│           ├── MemoryBudget.h         # Quotas par catégorie + éviction LRU sûre (refCount == 0)
│           └── AssetManager.h         # Façade principale loadAsync(), get(), pollCompleted(), hotReload
├── src/
│   ├── core/
│   ├── vfs/
│   ├── pak/
│   ├── io/
│   ├── assets/
│   └── platform/                      # Watchers & mmap/async I/O (win32, posix, macos, android)
├── cli/
│   └── main.cpp
├── examples/
│   ├── VfsModsAndPatchPak.cpp
│   ├── AsyncRangeStreaming.cpp
│   └── AssetDependenciesAndHotReload.cpp
├── tests/
│   ├── Contracts.cpp                  # UUID 128-bit, XXH64, VirtualPath anti-traversal, PakFormat
│   ├── VfsAndPakRegression.cpp        # Priorités DLC/Mods, déduplication, alignement 4KB, Patch Paks
│   ├── AsyncIoRegression.cpp          # Priorités, annulation, ReadRange concurrent, stress multi-thread
│   ├── AssetManagerRegression.cpp     # Dépendances, détection cycles, LRU eviction, Hot-Reload atomique
│   ├── SecurityCorruptionRegression.cpp # Archives tronquées/corrompues, traversal, bombes taille
│   └── Measurements.cpp               # Débit lecture .cypak GB/s, lookup O(log N), packing MB/s
├── scripts/
│   ├── build.py
│   ├── validate.py
│   └── build_android.py
└── third_party/
    └── manifest.json                  # Vide (zéro dépendance externe)
```

---

## 4. Spécifications Techniques Clés

### 4.1 VFS Multi-Montages & Surcharge Mods / DLC / Patchs
* Chemins virtuels canoniques en UTF-8 avec `/` (ex. `/engine/shaders/agx.spv`, `/game/meshes/ship.cyprisme`), insensibles aux séparateurs OS, rejetant systématiquement `..`, chemins absolus OS et octets nuls.
* Chaque `MountPoint` a une `MountPriority` :
  * `0` : Base Game (`base.cypak`)
  * `100` : DLC / Patch (`patch_1_2.cypak` — supporte les **Tombstones** pour masquer un fichier supprimé de l'archive de base !)
  * `200` : Mods utilisateur
  * `1000` : Dossier local dev *(en mode éditeur, les fichiers modifiés sur disque priment instantanément sur les `.cypak` !)*

### 4.2 Format d'Archive `.cypak` (Optimisé Streaming & Déduplication)
* **En-tête 48 octets (little-endian)** :
  * `magic[8] = {'C','Y','P','A','K','Y','R','\x01'}`
  * `entryCount`, `indexOffset`, `indexSize`, `dataAlignment` *(défaut 4096 octets)*, `flags`, `indexChecksumXxh64`.
* **Déduplication transparente** : si 50 scènes embarquent un même blob identique (même `contentHashXxh64` + même taille), plusieurs entrées d'index pointent vers la **même plage de données physiques** !
* **Lecture par plages (`ReadRange(offset, size)`)** : permet à **`Cyprisme`** de lire uniquement la Page 17 d'un `.cyprisme` et à **`CyTexyr`** de lire uniquement le Mip-0 ou la Tuile SVT `(x, y)` d'un `.cytex` **sans jamais lire ni décompresser tout le fichier** !
* **Compression par blocs via `IPakCompressor`** : les gros fichiers compressés peuvent être découpés en blocs indépendants (ex. 64 KB) → compatible 1:1 avec **`CyFold`** dès qu'il sera branché !

### 4.3 Asset Manager par UUID, Dépendances & Hot-Reload
* **Handles stables (`AssetHandle<T>`)** : les scènes `CyOrbe` / `CyKive` référencent les assets par **`AssetUuid` (128 bits)** → renommer ou déplacer un fichier dans `CyGameSDK` ne casse **jamais** aucune référence !
* **Chargement asynchrone non bloquant** : `loadAsync<T>(uuid, priority)` résout récursivement les dépendances déclarées dans `AssetRegistry` (avec détection de cycles), les soumet à `AsyncIoQueue`, appelle `IAssetLoader<T>::decodeOnWorker(...)` en tâche de fond, puis finalise sur le thread principal lors de `pollCompleted(budgetMs)` (zéro freeze !).
* **Hot-Reload atomique** : `FileWatcher` détecte une sauvegarde sur disque (avec debounce 100 ms) → recharge la nouvelle version dans un slot temporaire en tâche de fond → échange atomiquement les données de l'asset dans son handle existant et notifie les abonnés (`onAssetReloaded(uuid)`) !

---

## 5. Feuille de Route par Jalons (Exécution Séquentielle)

### Jalon 0 — Socle Projet, UUID 128-bit, XXH64, `VirtualPath` & VFS de Base
* [ ] Initialiser le dépôt (`LICENSE` MIT © 2026 MrMybal CyberAlien, `CMakeLists.txt`, `CMakePresets.json`, export `CyPakyrConfig.cmake`).
* [ ] Implémenter `core/` (`Hash` XXH64, `Uuid` 128-bit v4/v5, `Status`, `Types`), `vfs/VirtualPath.h` (anti-traversal), `vfs/MountPoint.h` (`LocalDirMount`, `MemoryMount`) et `vfs/Vfs.h`.
* **Validation** : `Contracts.cpp` (UUID, XXH64, rejet `../`, résolution multi-montages).

### Jalon 1 — Format `.cypak`, Déduplication, Patch Paks & CLI
* [ ] Implémenter `pak/` (`PakFormat`, `PakCompressor` avec `StoredRaw` + compression par blocs pluggable, `PakWriter` déterministe avec déduplication XXH64 + alignement 4 KB + génération de Patch Paks avec Tombstones, `PakReader` avec `mmap` & `ReadRange`), `PakArchiveMount` et `cli/main.cpp`.
* **Validation** : `VfsAndPakRegression.cpp` (déterminisme bit-à-bit, déduplication vérifiée, surcharge DLC/Patch/Tombstone, lecture `ReadRange` alignée 4 KB).

### Jalon 2 — `AsyncIoQueue` Prioritaire & `FileWatcher` Multiplateforme
* [ ] Implémenter `io/CancelToken.h`, `io/AsyncIoQueue.h` (4 priorités, annulation, `ReadRange` concurrent, `IoTelemetry`), `vfs/FileWatcher.h` (`win32`, `posix` inotify, `macos`, `MockFileWatcher` headless) et `AndroidApkMount` (compilable Android NDK).
* **Validation** : `AsyncIoRegression.cpp` (ordre de priorités, annulation propre sans fuite, stress-test 1 000 requêtes concurrentes sous ASan/TSan).

### Jalon 3 — Asset Manager par UUID, Dépendances, Budgets LRU & Hot-Reload
* [ ] Implémenter `assets/` (`AssetHandle`, `AssetLoader`, `AssetMeta` autonome + `IMetaCodec`, `AssetRegistry`, `MemoryBudget` LRU, `AssetManager` avec chargement async, graphe de dépendances anti-cycles et Hot-Reload atomique).
* **Validation** : `AssetManagerRegression.cpp` (chargement graphe multi-niveaux, détection de cycles, éviction LRU uniquement quand `refCount == 0`, Hot-Reload atomique via `MockFileWatcher`).

### Jalon 4 — Sécurité/Corruption, Benchmarks, Scripts & Handoff **Cyngine**
* [ ] Implémenter `tests/SecurityCorruptionRegression.cpp` (archives `.cypak` tronquées/bit-flippées, bombes d'index, path traversal → 0 crash/0 fuite sous ASan/UBSan) et `tests/Measurements.cpp`.
* [ ] Préparer les options CMake `CYPAKYR_ENABLE_CYFOLD=OFF` et `CYPAKYR_ENABLE_CYKIVE=OFF` (prêtes pour les intégrations ultérieures vers `CyFold` et `CyKive`).
* [ ] Finaliser `scripts/build.py`, `scripts/validate.py`, `scripts/build_android.py`, les 3 exemples et `docs/ConsumerHandoff.md`.

---

## 6. Consignes Opérationnelles pour l'Agent d'Implémentation

1. **Zéro dépendance externe** : tout `CyPakyr` est en C++20 pur (zéro téléchargement réseau au configure CMake).
2. **Sécurité chemins & archives** : tout chemin virtuel doit être normalisé et validé contre `../` ; tout `.cypak` doit vérifier bornes et checksum XXH64 avant allocation.
3. **Tests 100 % headless** : utiliser `MemoryMount` et `MockFileWatcher` (plus dossiers temporaires propres) pour des tests rapides et déterministes.
4. **Avancer jalon par jalon** : compiler sans warnings critiques (`/W4` / `-Wall -Wextra`) et passer 100 % des tests du jalon `N` avant d'ouvrir le jalon `N+1`.
