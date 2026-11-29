# Validation de CyPakyr 0.1.0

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
