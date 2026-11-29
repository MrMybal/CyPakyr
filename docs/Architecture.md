# Architecture de CyPakyr

CyPakyr est le système de fichiers et de données de Cyngine : VFS multi-montages, archives `.cypak`, I/O
asynchrone prioritaire, catalogue d'assets par UUID et hot-reload. **C++20 pur, aucune dépendance externe**, les API
OS sont isolées dans `src/platform/`.

```text
                 ┌────────────────────────── CyPakyr::Assets ──────────────────────────┐
  Moteurs ──────►│ AssetManager ─ AssetHandle<T> ─ AssetRegistry ─ MemoryBudget ─ .meta │
 (IAssetLoader)  └───────┬───────────────────────────────▲─────────────────────────────┘
                         │ readFile / readRange          │ FileWatcher events
                 ┌───────▼───────────────────────────────┴────── CyPakyr::Vfs ─────────┐
                 │ AsyncIoQueue (4 priorités, CancelToken, télémétrie)   FileWatcher    │
                 │ Vfs (priorités, tombstones, COW)  ─  VirtualPath (anti-traversal)    │
                 │ IMount : LocalDir │ Memory │ PakArchive (PakReader) │ AndroidApk       │
                 │ IByteSource : fichier (pread / ReadFile) │ mmap │ mémoire │ sous-plage │
                 └───────────────────────────────▲──────────────────────────────────────┘
                 ┌──────────── CyPakyr::Packer ──┴───┐       Ponts optionnels (OFF) :
                 │ PakWriter (déterministe, dédup,   │       CyFoldBridge → IPakCompressor
                 │ patchs/tombstones), diffPaks      │       CyKiveBridge → IMetaCodec
                 └───────────────────────────────────┘
```

## Cibles CMake

| Cible | Contenu | Dépend de |
| --- | --- | --- |
| `CyPakyr::Vfs` | core (Status, XXH64, UUID, ByteSource), VirtualPath, montages, Vfs, PakReader/PakArchiveMount, IPakCompressor, AsyncIoQueue, FileWatcher, AndroidApkMount | STL + OS |
| `CyPakyr::Packer` | PakWriter, patchs, `diffPaks` | Vfs |
| `CyPakyr::Assets` | AssetManager, AssetHandle, AssetRegistry, MemoryBudget, `.meta` | Vfs |
| `CyPakyr::CyPakyr` | les trois (+ ponts activés) | — |
| `CyPakyr::CyFoldBridge` | `CYPAKYR_ENABLE_CYFOLD=ON` : codecs CyFold Fast/Balanced | Vfs, CyFold::Core |
| `CyPakyr::CyKiveBridge` | `CYPAKYR_ENABLE_CYKIVE=ON` : codec `.meta` binaire | Assets, CyKive::Core |
| `cypakyr_cli` | `pack`, `patch`, `unpack`, `list`, `verify`, `diff`, `info` | CyPakyr |

## Principes
* **Erreurs explicites** : `Status` / `Result<T>` (codes stables), pas d'exception dans l'API.
* **Entrées hostiles par défaut** : chemins, archives, `.meta` et flux compressés sont validés avant usage ; toutes
  les allocations dépendant des données sont bornées par la taille réelle de la source ou une limite configurable.
* **Déterminisme** : archives bit-à-bit reproductibles, `.meta` texte stable, UUID v5 reproductibles.
* **Concurrence** : lectures sans état partagé (positionnelles), tables de montage copy-on-write, callbacks sans
  verrou, finalisation des assets sur le thread principal sous budget de temps.

## Organisation des sources
```text
include/cypakyr/{core,vfs,pak,io,assets,bridges}   API publique
src/{core,vfs,pak,io,assets,bridges}               implémentation portable
src/platform/                                       FileSource_{win32,posix}, FileWatcher_{win32,inotify,macos,fallback}, AndroidApkMount_android
tests/                                              une suite par jalon + sécurité + mesures + smoke CLI
examples/                                           mods/patchs, streaming par plages, dépendances + hot-reload
scripts/                                            build.py, validate.py, build_android.py
```
