# Validation de CyPakyr 0.2.1

Dernière campagne : 2026-11-29 — Windows 10 x64 (MSVC 19.40 et clang-cl 19.1.5, VS 2022), WSL Ubuntu 24.04
(GCC 13.3), Meta Quest 3 (Android 14, arm64-v8a, NDK r27).

## Suites de tests (CTest)

| Suite | Contenu | Vérifications |
| --- | --- | --- |
| `Contracts` | vecteurs XXH64 officiels + streaming, UUID v4/v5 (vecteur RFC `python.org`), `VirtualPath` (≈40 attaques de traversal / encodages), priorités multi-montages, `LocalDirMount` (symlinks, écriture atomique), montage/démontage concurrent | 208 |
| `VfsAndPakRegression` | déterminisme bit-à-bit, alignement 4096/512, déduplication (50 scènes → 1 blob), `ReadRange` 4 Ko mmap/pread, zéro-copie, compression par blocs pluggable, patchs + tombstones + chaînage, overlay Base/Patch/Mod/Dev, `diffPaks`, **hachages de pages** (plage corrompue détectée en mmap et pread, chevauchement de page, blocs compressés, cache, désactivation, archive sans table, tailles 1 K/4 K/64 K) | 336 |
| `CliSmoke` | `pack` ×2 (SHA-256 identiques), `verify`, `info`, `list`, `patch`, tombstone, `diff`, `unpack`, erreur sur fichier absent | — |
| `AsyncIoRegression` | 4 priorités + FIFO, annulation (token, `cancel(id)` en pause, en vol), 1000 `ReadRange` concurrents, backpressure, `shutdown`, callback qui lève, stress 1000 requêtes, télémétrie, **écritures asynchrones** (200 écritures concurrentes dont même fichier, aucun fichier temporaire résiduel, ordre lecture-après-écriture, annulation, montage en lecture seule), debounce + **`Overflow`**, watchers natif et polling | 1415 |
| `AssetManagerRegression` | `.meta`, registre et cycles, graphe multi-niveaux, échecs et récupération, LRU (`refCount == 0` uniquement, ordre, dépendances protégées), budget dur, hot-reload atomique, **cascade des dépendants** (texture → matériau → prefab, désactivable), **rescan sur `Overflow`** (seules les sources modifiées sont rechargées), **`.meta` à chaud** (changement de dépendance et de catégorie, ancienne dépendance libérée, cycle refusé et registre restauré, `.meta` partiel ignoré, changement de type refusé, nouvel asset), handles après destruction | 206 |
| `SecurityCorruptionRegression` | troncature à chaque longueur, chaque bit inversé (8 192 mutants), ~45 archives forgées avec checksums recalculés (bombes, traversal, UTF-8 surlong, champs de la table de pages), 4 000 mutants aléatoires, 20 000 chemins hostiles, 20 000 `.meta` fuzzés, corruption détectée en streaming (fichier entier **et plage**) | 315 |
| `example_*` | les 3 exemples exécutés et vérifiés | — |
| `BridgesRegression` | `CYPAKYR_ENABLE_CYFOLD/CYKIVE=ON` : CyFold.Fast/Balanced en blocs `.cypak`, `CyKiveMetaCodec` aller-retour + fuzz | 15 |
| **APK `AndroidApkMount`** (`scripts/android_apk_test.py`) | NativeActivity sans Java sur appareil : `AndroidApkMount` (stat, readRange, list, traversal), VFS + `AsyncIoQueue` sur assets APK, `.cypak` stockée non compressée lue **en place** par le descripteur de l'APK (vérifié), overlay assets APK au-dessus de la `.cypak`, asset compressé via le flux de repli | 38 |

## Matrice de compilation / exécution

| Configuration | Warnings | Résultat |
| --- | --- | --- |
| MSVC Debug `/W4 /permissive-` (+ `/WX` via `validate.py`) | 0 | 9/9 |
| MSVC Release (+ Measurements) | 0 | 9/9 + mesures |
| MSVC Debug **AddressSanitizer** | 0 | 9/9 |
| **clang-cl 19** Debug `/W4` + `-Wshadow -Wconversion -Wsign-conversion -Wnon-virtual-dtor -Wextra-semi -Wimplicit-fallthrough` | 0 | 9/9 |
| **clang-cl 19** RelWithDebInfo **ASan + UBSan** (runtimes compiler-rt vérifiés dans les binaires) | 0 | 5/5 |
| GCC 13 Debug **ASan + UBSan + LSan** `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion` | 0 | 9/9 |
| GCC 13 Debug **ThreadSanitizer** | 0 | 5 suites, **0 rapport** |
| Android NDK r27 clang, arm64-v8a, API 26, `-Werror` | 0 | 5 suites (2 168 vérifications, campagne initiale) + APK `AndroidApkMount` 38/38 sur **Meta Quest 3** |
| MSVC Release, ponts CyFold + CyKive activés | 0 | `BridgesRegression` 15/15 |
| macOS (FSEvents) | — | **non testé** (aucune machine macOS) |
| Clang Linux hors Android | — | **non testé** : pas de Clang dans la distribution WSL (rien n'a été installé) |

Seul avertissement restant dans les journaux : la dépréciation `cmake_minimum_required < 3.10` émise par le fichier
de toolchain du NDK lui-même (`android.toolchain.cmake`), pas par CyPakyr.

Défauts trouvés et corrigés pendant les campagnes :
* `Result<T>::value() &&` renvoyait `T&&` ⇒ `for (auto& e : vfs.list(dir).value())` pendait (ASan MSVC et GCC) ;
  renvoie désormais `T` par valeur.
* Backend `win32` : la première `ReadDirectoryChangesW` était émise par le thread de service ⇒ une écriture juste
  après `watch()` pouvait être perdue ; elle est maintenant armée dans `watch()`.
* `LocalDirMount::write` utilisait un nom temporaire fixe ⇒ deux écrivains concurrents (écritures asynchrones) se
  seraient écrasés ; nom unique par écriture, et les fichiers temporaires en cours ne sont jamais listés.

## Campagne dans les conditions de Cyngine (2026-12-04)

`python scripts/validate_cyngine.py --repeat 15` (et `--wsl` pour Linux) : Clang 23.1.7, CMake 4.5.1 et Ninja
1.13.2 du moteur, son fichier de chaîne, `CYPAKYR_CYNGINE_TIER` (options strictes du moteur, `/WX` ou
`-Werror`, aucune contraction flottante), les deux ponts compilés (`CYPAKYR_HAS_CYFOLD`, `CYPAKYR_HAS_CYKIVE`),
l'outil en ligne de commande, les exemples et la suite de mesures (compilée, non chronométrée). Dépendances
compilées dans chaque palier avec la même chaîne :

| Bibliothèque | Révision |
| --- | --- |
| CySokl | `2648905ac0d0e5c8a8139c1c43a048971232db11` (0.3.0) |
| CySkalyr | `b4f0ab17dd084d68ef076300d04953c19e4a944f` (0.11.0) |
| CyKive | `027eb99b39337570a0b7fad6d93e4e948e4e924e` (0.4.0) |
| CyFold | `684c92b30f1fce8757ce271ab6df06241049a609` (0.2.0) |
| CyInsightLib (trace) | `3f8c9f4273372006e6fb051f60b3a90e4671e704` (0.1.0) |

| Plateforme | Debug | Development | Test | Shipping | Avertissements |
| --- | --- | --- | --- | --- | --- |
| Windows x64 (`clang-cl`) | 12/12 | 12/12 | 12/12 | 12/12 | 0 |
| Linux x64 sous WSL Ubuntu 24.04 (`clang++`) | 12/12 | 12/12 | 12/12 | 12/12 | 0 |
| Windows x64, trace CyInsightLib active | 12/12 | 12/12 | 12/12 | (trace coupée) | 0 |

Avec la trace, `TraceRegression` et `TraceCliSmoke` remplacent `TraceDisabled` ; `TraceInstalledConsumer` n'est pas
enregistré avec un fichier de chaîne (compilation croisée pour CMake). Dans chaque palier, `AsyncIoRegression` et `AssetManagerRegression` ont été relancées 15 fois de suite sans échec.
Sous WSL, le dossier de construction est sur le disque Windows (`/mnt/d`, 9p) : le cas de surveillance dans le
dossier de travail y passe par le repli par balayage détecté automatiquement.

Nouveaux cas de `AsyncIoRegression` : file autonome (exécuteur possédé, ordre des priorités, destruction avec
travail en attente), exécuteur de l'hôte (aucune requête hors de son fil, une requête par travail remis), file
détruite pendant que l'exécuteur garde encore le travail d'un coureur (l'état partagé survit puis est libéré),
`shutdown()` depuis un callback (avec un seul coureur, avec deux callbacks simultanés, et destruction de la file
depuis son propre callback), exécuteur qui exécute dans `post()`.

Défaut trouvé et corrigé : dans la copie du moteur, `shutdown()` appelé depuis un callback attendait les
requêtes encore en file, que plus aucun coureur ne pouvait servir quand `workerCount` vaut 1 (ou quand
l'exécuteur n'a qu'un fil) : blocage. Il livre maintenant lui-même ces annulations.

## 0.2.1 : CySkalyr 0.12.0 (2026-12-04)

CyPakyr n'inclut pas CySkalyr : il l'atteint par le paquet de CyKive, qui demande `CySkalyr 0.9` (même version
majeure, donc 0.12 accepté). Aucun changement de code ; la version passe en 0.2.1.

`python scripts/validate_cyngine.py --wsl --repeat 10 --cyinsight-source <CyInsightLib v0.1.1>`, mêmes conditions
que pour 0.2.0, la trace active en Debug, Development et Test :

| Bibliothèque | Révision |
| --- | --- |
| CySokl | `a2a6c2db879d62883dbf362215f814ddb6dfc73e` (0.3.1) |
| CySkalyr | `a1414a456c77c6c38cd94f8012d2d67cb36ef8bf` (0.12.0) |
| CyKive | `2c1022517d804381c9630a2db93916f80431790f` (0.4.1) |
| CyFold | `0edf4c1ef0172af2d3a5d2b29e58764ec27204a7` (0.3.0) |
| CyInsightLib (trace) | `bc844721f2c1be0d037cc506be4f7d0d921329a4` (0.1.1, étiquette `v0.1.1`) |

Les révisions de CySokl, CyKive et CyFold ne sont plus celles notées pour 0.2.0 : leur historique a été réécrit,
et chaque nouveau commit a le même arbre que l'ancien. La copie de CyFold portait une modification non commitée qui
ne touche que le numéro de version (vers 0.3.1) et sa documentation.

| Plateforme | Debug | Development | Test | Shipping | Avertissements |
| --- | --- | --- | --- | --- | --- |
| Windows x64 (`clang-cl`), trace active sauf Shipping | 12/12 | 12/12 | 12/12 | 12/12 | 0 |
| Linux x64 sous WSL (`clang++`), trace active sauf Shipping | 12/12 | 12/12 | 12/12 | 12/12 | 0 |

`AsyncIoRegression` et `AssetManagerRegression` relancées 10 fois par palier sans échec.

Ponts contre les préfixes officiels des dépôts frères, sans `CMAKE_PREFIX_PATH` (MSVC Release, avertissements en
erreurs) : CMake trouve `CyFold/build/install`, `CyKive/build/install`, `CySkalyr/build/install` (0.12.0) et
`CySokl/build/install` ; 7/7 dont `BridgesRegression`.

Préfixes officiels `build/install` et `build/install-linux` réinstallés en 0.2.1 par
`python scripts/install_prefixes.py` (consommateur `CyPakyr 0.2.1 EXACT`, Debug et Release, sur chaque copie).

## 0.2.0 : dépendances mises à jour (2026-12-04)

`python scripts/validate_cyngine.py --repeat 10 --cyinsight-source <CyInsightLib v0.1.1>` sous Windows et sous
Linux (WSL), mêmes conditions que la campagne précédente, la trace active en Debug, Development et Test :

| Bibliothèque | Révision |
| --- | --- |
| CySokl | `b9a4545725c749f9423e568a0be0f49d4e69491f` (0.3.1) |
| CySkalyr | `24ba251218c2eb33ded0c35f72d2fa1ba6d750be` (0.11.1) |
| CyKive | `a972acb23ed6dae40ebc2f9749e9ead91a0dffe6` (0.4.1) |
| CyFold | `64b2d241ea4f33b70d995bf375e830fccb0be4a3` (0.3.0) |
| CyInsightLib (trace) | `bc844721f2c1be0d037cc506be4f7d0d921329a4` (0.1.1, étiquette `v0.1.1`) |

| Plateforme | Debug | Development | Test | Shipping | Avertissements |
| --- | --- | --- | --- | --- | --- |
| Windows x64 (`clang-cl`), trace active sauf Shipping | 12/12 | 12/12 | 12/12 | 12/12 | 0 |
| Linux x64 sous WSL (`clang++`), trace active sauf Shipping | 12/12 | 12/12 | 12/12 | 12/12 | 0 |

`AsyncIoRegression` et `AssetManagerRegression` relancées 10 fois par palier sans échec.

Défaut trouvé et corrigé : sous Linux, la trace ne compilait pas avec les options du moteur. Clang 23 signale le
`__COUNTER__` des macros de CyInsightLib comme une extension C2y sous `-Wpedantic`, et `-Werror` en fait une
erreur (la campagne précédente n'avait activé la trace que sous Windows, où `clang-cl` en `/W4` ne le signale
pas). Les cibles de CyPakyr reçoivent `-Wno-c2y-extensions`, après `-Wpedantic`, quand la trace est active et
que le compilateur connaît l'avertissement.

Préfixes officiels réinstallés par `python scripts/install_prefixes.py` : `build/install` (Windows, MSVC) et
`build/install-linux` (Linux, GCC), Debug et Release. Le paquet de chaque préfixe est d'abord installé dans une
copie, où un consommateur qui demande `CyPakyr 0.2.0 EXACT` est compilé avec les avertissements en erreurs et
exécuté dans les deux configurations, puis la copie est recopiée sur le préfixe.

Ponts contre les préfixes officiels des dépôts frères, sans `CMAKE_PREFIX_PATH` (MSVC Release, avertissements en
erreurs) : CMake trouve `CyFold/build/install` (0.3.0), `CyKive/build/install` (0.4.1) et, pour le paquet de CyKive,
`CySkalyr/build/install` et `CySokl/build/install` ; 7/7 dont `BridgesRegression`.

## Mesures (MSVC Release, informatif)

| Mesure | Valeur |
| --- | --- |
| XXH64 | 15,2 Go/s (chargements `memcpy`, contre 3,1 Go/s en lecture octet par octet) |
| Packing (2 000 × 64 Ko, déduplication + hachages de pages, disque) | 2,4 Go/s |
| Lecture séquentielle `.cypak` mmap / pread (pages vérifiées) | 6,0 / 3,3 Go/s |
| Lectures de tuiles 4 Ko aléatoires mmap / pread (1 thread, pages vérifiées) | 3,4 M/s / 356 k/s |
| Recherche O(log N) sur 100 000 entrées | 156 ns |
| `AsyncIoQueue` 4 workers, 20 000 `ReadRange` 4 Ko soumis d'un coup | 1,35 M req/s (p99 2,8 ms de file d'attente) |

La première campagne a tourné pendant qu'un autre build saturait la machine ; les écarts avec ces chiffres ne
mesurent donc pas uniquement les optimisations.

## Reproduire

```bash
python scripts/validate.py                 # Debug + Release + ASan en /WX, install build/install, consommateur find_package
python scripts/validate.py --wsl           # + GCC ASan/UBSan et TSan dans WSL
python scripts/build_android.py --tests    # puis adb push des suites dans /data/local/tmp, TMPDIR=<dossier>/tmp
python scripts/android_apk_test.py         # APK AndroidApkMount : installe, exécute, lit le résultat, désinstalle
cmake --preset unix-asan && cmake --build --preset unix-asan && ctest --preset unix-asan   # Linux/macOS
```
