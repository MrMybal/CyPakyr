# CyPakyr

**Système de fichiers et de données de Cyngine** — C++20 autonome (MIT, zéro dépendance tierce) :

* **VFS** à montages superposés et prioritaires — Base 0 < DLC/Patch 100 < Mods 200 < Dev local 1000 — sur dossiers,
  archives `.cypak`, mémoire et assets d'APK Android ; protection stricte anti path-traversal (`../` interdit).
* **Archives `.cypak`** — déterministes bit-à-bit, magic `"CYPAKYR\x01"`, déduplication par contenu XXH64, blobs
  alignés sur 4 Ko (DMA / mmap / zéro-copie), `ReadRange` qui ne décode que les blocs touchés, **patchs incrémentaux
  avec tombstones**, `IPakCompressor` pluggable (`StoredRaw` intégré, codecs CyFold via le pont optionnel).
* **`AsyncIoQueue`** — 4 niveaux de priorité, annulation `CancelToken`, lectures par plages concurrentes, télémétrie.
* **`FileWatcher`** — backends win32 / inotify / FSEvents / polling + `MockFileWatcher` déterministe.
* **`AssetManager`** — `AssetUuid` 128 bits, `AssetHandle<T>` générationnel, chargement asynchrone avec graphe de
  dépendances et détection de cycles, budgets mémoire par catégorie avec éviction LRU sûre, hot-reload atomique en
  direct, `.meta` autonome + interface `IMetaCodec`.

## Compilation

```bash
cmake --preset windows-msvc-release        # ou unix-release
cmake --build --preset windows-msvc-release
ctest --preset windows-msvc-release
cmake --install build/windows-msvc-release --prefix build/install
```

Intégration : `find_package(CyPakyr CONFIG REQUIRED)` puis `target_link_libraries(app PRIVATE CyPakyr::CyPakyr)`.
Les ponts `CYPAKYR_ENABLE_CYFOLD` et `CYPAKYR_ENABLE_CYKIVE` sont **désactivés par défaut** ; CyPakyr compile et passe
tous ses tests sans CyFold ni CyKive.

Documentation : voir [docs/](docs/) — en particulier [ConsumerHandoff.md](docs/ConsumerHandoff.md) pour Cyngine,
CyTexyr, Cyprisme, CyPhonyr et CyGameSDK, et [Validation.md](docs/Validation.md) pour l'état des tests.

Licence MIT — Copyright © 2026 MrMybal CyberAlien.
