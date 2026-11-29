# Validation de CyPakyr 0.1.0

Dernière campagne : 2026-11-29, machine Windows 10 x64 (MSVC 19.40, VS 2022) + WSL Ubuntu 24.04 (GCC 13.3).

## Suites de tests (CTest)

| Suite | Jalon | Contenu | Vérifications |
| --- | --- | --- | --- |
| `Contracts` | 0 | vecteurs XXH64 officiels + streaming, UUID v4/v5 (vecteur RFC `python.org`), `VirtualPath` (≈40 attaques de traversal / encodages), priorités multi-montages, `LocalDirMount` (symlinks, écriture atomique), montage/démontage concurrent | 208 |
| `VfsAndPakRegression` | 1 | déterminisme bit-à-bit (ordre d'insertion, séparateurs, fichier vs mémoire), alignement 4096/512, déduplication (50 scènes → 1 blob), `ReadRange` 4 Ko mmap/pread, zéro-copie, compression par blocs pluggable, patchs + tombstones + chaînage, overlay Base/Patch/Mod/Dev, `diffPaks` | 289 |
| `CliSmoke` | 1 | `pack` ×2 (SHA-256 identiques), `verify`, `info`, `list`, `patch` (résumé exact), tombstone listée, `diff`, `unpack`, erreur sur fichier absent | — |
| `AsyncIoRegression` | 2 | ordre des 4 priorités + FIFO, annulation (token avant exécution, `cancel(id)` en pause, en vol entre chunks), 1000 `ReadRange` concurrents (8 workers, mémoire + `.cypak` mmap), backpressure `Busy`, `shutdown` (callbacks `Cancelled` exactement une fois), callback qui lève, stress 1000 requêtes mixtes, télémétrie ; debounce `MockFileWatcher` ; watcher natif + polling sur vrais fichiers | 1193 |
| `AssetManagerRegression` | 3 | codec `.meta` (aller-retour, déterminisme, 15 rejets), registre (doublons, rename, ordre, cycles Tarjan, `scanMeta`), graphe multi-niveaux (ordre de finalisation, décodage hors thread principal), échecs (cycle, UUID inconnu, loader absent, type incompatible, fichier absent, propagation `DependencyFailed`, récupération), LRU (uniquement `refCount == 0`, ordre LRU, dépendances protégées, slots recyclés avec nouvelle génération), budget dur, hot-reload atomique (debounce, swap, ancienne version vivante, rejet d'une sauvegarde cassée, rechargement manuel, lecteur concurrent sans état déchiré), handles après destruction | 168 |
| `SecurityCorruptionRegression` | 4 | troncature à **chaque** longueur, **chaque** bit de l'archive inversé (8 192 mutants), ~40 archives forgées avec checksums recalculés (bombes `entryCount`/`indexSize`/`blockCount`/table de chaînes, décompression géante, traversal `../`, chemins absolus, UTF-8 surlong, NUL, doublons, désalignement, tombstone illégale, blocs hors bornes, flux RLE malveillant), 4 000 mutants aléatoires, 20 000 chemins hostiles sur `LocalDirMount` (lecture + écriture), 20 000 `.meta` fuzzés, corruption détectée en streaming | 310 |
| `example_*` | 4 | les 3 exemples exécutés et vérifiés | — |
| `BridgesRegression` | 4 | uniquement avec `CYPAKYR_ENABLE_CYFOLD/CYKIVE=ON` : CyFold.Fast/Balanced en blocs `.cypak` (+ `ReadRange`), `CyKiveMetaCodec` aller-retour + 5 000 entrées fuzzées | 15 |

Résultat bit-flips : 4 064 mutants rejetés à l'ouverture (en-tête + index, checksums), 4 008 détectés à la lecture
(XXH64 de contenu), 88 inoffensifs (octets de remplissage), **0 corruption silencieuse**.

## Matrice de compilation / exécution

| Configuration | Warnings | Résultat |
| --- | --- | --- |
| MSVC Debug `/W4 /permissive-` (+ `/WX` via `validate.py`) | 0 | 9/9 |
| MSVC Release (+ Measurements) | 0 | 9/9 + mesures |
| MSVC Debug **AddressSanitizer** | 0 | 9/9 (deux passes) |
| GCC 13 Debug **ASan + UBSan + LSan** `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion` | 0 | 9/9 (deux passes) |
| GCC 13 Debug **ThreadSanitizer** (ASLR désactivé, requis par TSan) | 0 | 5 suites, **0 rapport TSan** |
| Android NDK r27 clang, arm64-v8a, API 26, `-Werror` | 0 | compile (lib, CLI, tests) ; 5 suites exécutées sur **Meta Quest 3 (Android 14)** : 2 168/2 168 vérifications, backend `inotify` validé |
| MSVC Release, `CYPAKYR_ENABLE_CYFOLD=ON` + `CYPAKYR_ENABLE_CYKIVE=ON` | 0 | `BridgesRegression` 15/15 |
| macOS (FSEvents) | — | **non testé** (aucune machine macOS disponible) |

`AndroidApkMount` lui-même n'est pas couvert par ces exécutions : il exige un `AAssetManager`, donc une application
empaquetée (APK + JNI). Il compile, mais reste à valider dans une vraie application Android.

Défauts trouvés et corrigés pendant la campagne :
* `Result<T>::value() &&` renvoyait `T&&` ⇒ `for (auto& e : vfs.list(dir).value())` pendait (détecté par ASan MSVC et
  GCC) ; renvoie désormais `T` par valeur.
* Backend `win32` : la première `ReadDirectoryChangesW` était émise par le thread de service ⇒ une écriture juste
  après `watch()` pouvait être perdue (1 échec sur 3 de l'exemple hot-reload) ; elle est maintenant armée dans
  `watch()` (0 échec sur 15 exécutions, test durci sans délai d'attente).

## Mesures (MSVC Release, informatif)

| Mesure | Valeur |
| --- | --- |
| XXH64 | 3,1 Go/s |
| Packing (2 000 × 64 Ko, déduplication, disque) | 1,1 Go/s |
| Lecture séquentielle `.cypak` mmap / pread | 4,6 / 4,0 Go/s |
| Lectures de tuiles 4 Ko aléatoires mmap / pread (1 thread) | 1,46 M/s / 175 k/s |
| Recherche O(log N) sur 100 000 entrées | 276 ns |
| `AsyncIoQueue` 4 workers, 20 000 `ReadRange` 4 Ko soumis d'un coup | 715 k req/s (p50 6,5 ms, p99 13 ms de file d'attente) |

## Reproduire

```bash
python scripts/validate.py          # Debug + Release + ASan en /WX, install build/install, consommateur find_package
python scripts/validate.py --wsl    # + GCC ASan/UBSan et TSan dans WSL
python scripts/build_android.py --tests
# puis : adb push <build>/<Suite> /data/local/tmp/cypakyr/ ; adb shell "cd /data/local/tmp/cypakyr && TMPDIR=$PWD/tmp ./<Suite>"
cmake --preset unix-asan && cmake --build --preset unix-asan && ctest --preset unix-asan   # Linux/macOS
```
