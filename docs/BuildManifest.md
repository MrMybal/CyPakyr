# Manifeste de construction

Ce qu'un projet qui compile les sources de CyPakyr avec son propre système de construction (Cyngine le fait)
doit savoir. `CMakeLists.txt` est la référence ; ce fichier dit la même chose en mots et doit rester à jour
avec lui.

## Sources

C++20. Dossier d'inclusion : `include/`. Aucun fichier en C, aucun fichier généré.

### Compilées avec les options du module

```text
# CyPakyr::Vfs (fichiers, archives, E/S asynchrones, surveillance)
src/core/Status.cpp
src/core/Hash.cpp                     XXH64
src/core/Uuid.cpp                     UUID v4 / v5
src/core/ByteSource.cpp
src/vfs/VirtualPath.cpp
src/vfs/MountPoint.cpp                LocalDirMount, MemoryMount
src/vfs/Vfs.cpp
src/pak/PakFormat.cpp
src/pak/PakCompressor.cpp
src/pak/PakReader.cpp
src/io/AsyncIoQueue.cpp               file prioritaire ; ne possède aucun fil
src/io/ThreadIoExecutor.cpp           exécuteur par défaut (fils) : voir « Fils » plus bas
src/vfs/FileWatcher.cpp               anti-rebond, surveillance par balayage, MockFileWatcher

# CyPakyr::Packer
src/pak/PakWriter.cpp

# CyPakyr::Assets (le module Resources de Cyngine)
src/assets/AssetMeta.cpp
src/assets/AssetRegistry.cpp
src/assets/MemoryBudget.cpp
src/assets/AssetManager.cpp
```

### Sources de plateforme : une seule série par cible

| Plateforme | Fichiers |
|---|---|
| Windows | `src/platform/FileSource_win32.cpp`, `src/platform/FileWatcher_win32.cpp` |
| Linux | `src/platform/FileSource_posix.cpp`, `src/platform/FileWatcher_inotify.cpp` |
| Android | les deux de Linux + `src/platform/AndroidApkMount_android.cpp` |
| macOS | `src/platform/FileSource_posix.cpp`, `src/platform/FileWatcher_macos.cpp` |
| autres | `src/platform/FileSource_posix.cpp`, `src/platform/FileWatcher_fallback.cpp` |

Aucun fichier n'a d'options à lui (pas de noyau SIMD).

### Ponts optionnels

| Fichier | Module | Dépend de |
|---|---|---|
| `src/bridges/CyFoldBridge.cpp` | avec `CyPakyr::Vfs` | CyFold (`CyFold::Core`) |
| `src/bridges/CyKiveBridge.cpp` | avec `CyPakyr::Assets` | CyKive (`CyKive::Core`) |

**Rien hors de `assets/` et du pont CyKive n'inclut `cypakyr/assets/*`**, sauf l'en-tête parapluie
`include/cypakyr/CyPakyr.h` : le moteur peut couper la bibliothèque en deux modules (fichiers sans les
ressources, puis ressources) en remplaçant seulement cet en-tête.

## Définitions

| Définition | Où | Valeur |
|---|---|---|
| `CYPAKYR_HAS_CYFOLD=1` | le pont CyFold et ses utilisateurs | Le pont CyFold est compilé. Cyngine : 1. |
| `CYPAKYR_HAS_CYKIVE=1` | le pont CyKive et ses utilisateurs | Le pont CyKive est compilé. Cyngine : 1. |
| `CYPAKYR_TRACE_ENABLED` | les sources de CyPakyr (privé, `src/Trace.h`) | Sans définition : suit `CYINSIGHTLIB_ENABLED`, sinon 0. À 1, CyPakyr inclut `<CyInsightLib/Macros.hpp>` et doit être lié au runtime partagé de CyInsightLib. |

## Options de compilation

Rien de plus que les options du module. Sous Clang (et `clang-cl`), CyPakyr est compilé avec
`-ffp-contract=off -fno-fast-math` et jamais `/fp:precise` à côté. CyPakyr n'utilise pas `__COUNTER__`
et ne contient aucun `#pragma warning`. Exception, avec la trace seulement : les macros de CyInsightLib utilisent
`__COUNTER__`, que Clang 23 signale sous `-Wpedantic` ; le module ajoute alors `-Wno-c2y-extensions` (après
`-Wpedantic`, jamais avec `clang-cl`).

## Programmes de shader

Aucun.

## Bibliothèques du système

| Plateforme | Bibliothèques |
|---|---|
| Windows | aucune en plus des bibliothèques par défaut |
| Linux | `pthread` (`Threads::Threads`) |
| Android | `android` (+ `log` pour le test sur appareil) |
| macOS | `-framework CoreServices` |

## Dépendances

| Bibliothèque | Version | Révision validée | Nécessaire |
|---|---|---|---|
| CyFold | 0.3 | `0edf4c1ef0172af2d3a5d2b29e58764ec27204a7` (0.3.0) | pour le pont CyFold seulement |
| CyKive | 0.4 | `2c1022517d804381c9630a2db93916f80431790f` (0.4.1) | pour le pont CyKive seulement |
| CySokl | 0.3 (par CyKive) | `a2a6c2db879d62883dbf362215f814ddb6dfc73e` (0.3.1) | par CyKive ; CyPakyr ne l'inclut pas |
| CySkalyr | 0.12 (par CyKive, qui demande 0.9) | `a1414a456c77c6c38cd94f8012d2d67cb36ef8bf` (0.12.0) | par CyKive ; CyPakyr ne l'inclut pas |
| CyInsightLib | 0.1.1 | `bc844721f2c1be0d037cc506be4f7d0d921329a4` (`v0.1.1`) | seulement quand `CYPAKYR_TRACE_ENABLED` vaut 1, un seul runtime partagé pour tout le processus |

Le reste de CyPakyr ne dépend que de la bibliothèque standard C++ et des API du système isolées dans
`src/platform`.

## Regroupement des sources (unity build)

Non vérifié : compiler les sources fichier par fichier.

## Fils, allocations, processus

- **Fils.** `AsyncIoQueue` ne possède aucun fil : son travail passe par un `IIoExecutor`
  (`include/cypakyr/io/IoExecutor.h`) dont l'unique opération remet un travail à exécuter en arrière-plan.
  Construite avec l'exécuteur de l'hôte (`AsyncIoQueue(vfs, executor, config)`), elle n'en crée aucun.
  Construite sans (`AsyncIoQueue(vfs, config)`, usage autonome), elle possède un `ThreadIoExecutor` de
  `workerCount` fils (`src/io/ThreadIoExecutor.cpp`) : c'est le seul endroit de CyPakyr qui crée des fils,
  et un hôte qui donne toujours son exécuteur n'y passe jamais.
- **Surveillances de dossier** : aucune n'a de fil. Windows arme la lecture `ReadDirectoryChangesW` sur le
  dossier, Linux lit un descripteur inotify non bloquant, la surveillance par balayage parcourt ses racines
  dans `poll()`. Exception : `src/platform/FileWatcher_macos.cpp` (FSEvents) garde sa file GCD.
- **Avant `main`** : seuls les descripteurs de compteurs de trace (`CYPAKYR_TRACE_COUNTER_DEFINE`, quand la
  trace est compilée) ; rien qui alloue.
- **Allocations gardées après le travail** : aucune. `PakCompressorRegistry::defaultRegistry()` rend un
  registre neuf à chaque appel. Restent des variables statiques sans allocation : le générateur des UUID v4
  (`std::mt19937_64`, `src/core/Uuid.cpp`), un compteur atomique de noms temporaires
  (`src/vfs/MountPoint.cpp`) et un pointeur `thread_local` (la file dont un coureur occupe le fil,
  `src/io/AsyncIoQueue.cpp`).
- Aucun processus lancé, rien de téléchargé à l'exécution (l'option de trace récupère CyInsightLib à la
  configuration seulement si aucun paquet n'est trouvé, et jamais avec `FETCHCONTENT_FULLY_DISCONNECTED=ON`).

## Tests

| Test | Source |
|---|---|
| `Contracts` | `tests/Contracts.cpp` |
| `VfsAndPakRegression` | `tests/VfsAndPakRegression.cpp` |
| `AsyncIoRegression` | `tests/AsyncIoRegression.cpp` |
| `AssetManagerRegression` | `tests/AssetManagerRegression.cpp` |
| `SecurityCorruptionRegression` | `tests/SecurityCorruptionRegression.cpp` |
| `BridgesRegression` | `tests/BridgesRegression.cpp` (avec au moins un pont) |
| `TraceRegression` / `TraceDisabled` | `tests/TraceRegression.cpp` (trace compilée) / `tests/TraceDisabled.cpp` (sans) |
| `CliSmoke`, `TraceCliSmoke`, `TraceInstalledConsumer` | scripts CMake (avec l'outil en ligne de commande / l'installation) |
| `Measurements` | `tests/Measurements.cpp` (mesures, étiquette `measurement`) |

`tests/TestHarness.h` est inclus par les suites. Les suites passent à leurs files l'exécuteur
`cypakyr::test::executor()` (un `ThreadIoExecutor` de 8 fils tenu par `main`) ; la copie du moteur remplace
ce seul en-tête pour donner les fils de fond de son pool. Aucune suite ne compte sur `assert` : elles
passent avec et sans `NDEBUG`.

## Construire dans les conditions de Cyngine

`CYPAKYR_CYNGINE_STRICT=ON` applique les options du moteur à toutes les cibles de CyPakyr (Clang
seulement) : `/W4 /WX /Zi /EHsc /utf-8 /clang:-ffp-contract=off /clang:-fno-fast-math`, `/MD`,
`_ITERATOR_DEBUG_LEVEL=0` avec `clang-cl` ; `-Wall -Wextra -Wpedantic -Werror -g -fno-omit-frame-pointer
-ffp-contract=off -fno-fast-math -fuse-ld=lld`, code indépendant de la position et libstdc++ statique dans
les exécutables avec Clang. `CYPAKYR_CYNGINE_TIER=Debug|Development|Test|Shipping` ajoute l'optimisation et
les définitions du palier (`CYNGINE_BUILD_<PALIER>`, `CYNGINE_ASSERTS`, `NDEBUG` en Test et Shipping,
ThinLTO en Shipping) et implique les options strictes.

`scripts/validate_cyngine.py` configure, construit et teste les quatre paliers avec le fichier de chaîne du
moteur, sous Windows et (avec `--wsl`) sous Linux, avec les deux ponts, l'outil en ligne de commande et les
exemples. Il compile CySokl, CySkalyr, CyKive et CyFold pour chaque palier avec la même chaîne dans
`build/deps/` (rien n'est écrit dans leurs dépôts) et affiche la révision de chacun. `--cyinsight-source
<copie>` active la trace en Debug, Development et Test, comme le moteur ; `--repeat N` relance les suites
d'E/S N fois par palier. Le moteur doit avoir été préparé sur la machine (`CyngineCore/Scripts/Setup.ps1`).
