# CyPakyr — Historique des versions

## État actuel et limites

La bibliothèque porte la version **0.2.1**.
Le format d'archive reste **.cypak v1**. Le lecteur documentaire utilise séparément
**CyDoc 0.2.0**. Cette distribution contient les sources à compiler.

- Le backend FSEvents de macOS reste à valider sur une machine macOS.
- Clang sous Linux est validé avec le Clang 23.1.7 de Cyngine sous WSL (Ubuntu 24.04) ; pas encore sur une machine Linux native.
- Les codecs CyFold et les métadonnées CyKive nécessitent leurs ponts optionnels, désactivés par défaut.
- XXH64 détecte la corruption ; les archives ne proposent ni chiffrement ni signature cryptographique.
- Aucun décodeur de textures, de maillages ou de sons ni backend GPU n'est fourni.
- Après un débordement du watcher, les sources résidentes sont rescannées ; les métadonnées nécessitent un nouveau `scanMeta` explicite.

Les problèmes peuvent être signalés dans le [suivi GitHub](https://github.com/MrMybal/CyPakyr/issues).
Il n'existe pas de liste publiée de tickets corrigés par version.

## 0.2.1 — 4 décembre 2026

Mise à jour des dépendances : aucun changement d'interface ni de comportement ; le paquet demande toujours 0.2
(`SameMinorVersion`).

- Validé avec CySkalyr 0.12.0 (`a1414a4`), que CyPakyr n'atteint qu'à travers le paquet de CyKive (CyKive
  demande CySkalyr 0.9 et accepte 0.12). CyPakyr n'inclut aucun en-tête de CySkalyr : rien ne change dans sa
  construction.
- `docs/BuildManifest.md` donne les révisions actuelles. CySokl 0.3.1, CyKive 0.4.1 et CyFold 0.3.0 ont
  maintenant de nouveaux identifiants de commit, avec les mêmes arbres que ceux notés pour 0.2.0.
- Les préfixes officiels `build/install` et `build/install-linux` sont réinstallés en 0.2.1.

## 0.2.0 — 4 décembre 2026

Ajouts d'interface (`IIoExecutor`, constructeur d'`AsyncIoQueue` qui prend un exécuteur, `writeFile`, hachages
par page) : version mineure 0.2.0. Le code écrit pour 0.1 compile sans changement ; le paquet demande 0.2
(`SameMinorVersion`).

- `AsyncIoQueue` ne possède plus de thread : son travail passe par un `IIoExecutor` (`cypakyr/io/IoExecutor.h`,
  une opération : remettre un travail). Une requête par travail, au plus `workerCount` à la fois, état partagé
  avec le travail en cours : une file détruite pendant qu'un coureur se termine ne touche rien de libéré.
  `AsyncIoQueue(vfs, executor, config)` ne démarre aucun thread ; `AsyncIoQueue(vfs, config)` garde le
  comportement précédent avec un `ThreadIoExecutor` de `workerCount` threads. `shutdown()` appelé depuis un
  callback livre lui-même les annulations restantes et n'attend jamais son propre thread.
- Surveillances de fichiers sans thread (win32, inotify, balayage) : le système range les notifications et
  `poll()` les ramasse ; le balayage a lieu dans `poll()`. Sous Linux, les racines sur un système de fichiers
  qu'inotify ne voit pas (disques Windows sous WSL, NFS, SMB, FUSE) sont détectées par `statfs()` et balayées.
- `PakCompressorRegistry::defaultRegistry()` rend un registre neuf à chaque appel : rien n'est gardé jusqu'à la fin.
- `CYPAKYR_TRACE_ENABLED` suit `CYINSIGHTLIB_ENABLED` quand il n'est pas défini ; la trace optionnelle épingle CyInsightLib
  0.1.1 (étiquette `v0.1.1`, `bc84472`) et un paquet installé doit être en 0.1.1. Correction : une construction
  tracée sous Clang avec `-Wpedantic -Werror` n'échoue plus sur le `__COUNTER__` des macros de CyInsightLib
  (extension C2y pour Clang 23) : les cibles de CyPakyr reçoivent `-Wno-c2y-extensions` quand le compilateur le connaît.
- Conditions de construction de Cyngine : `CYPAKYR_CYNGINE_STRICT`, `CYPAKYR_CYNGINE_TIER`, aucune contraction
  flottante sous Clang, `scripts/validate_cyngine.py` (quatre paliers, Windows et Linux, deux ponts),
  `docs/BuildManifest.md`. Validé avec CySokl 0.3.1, CySkalyr 0.11.1, CyKive 0.4.1 et CyFold 0.3.0.
- Préfixes officiels : `scripts/install_prefixes.py` installe `build/install` (Windows) et `build/install-linux`
  en passant par une copie vérifiée. Avec un pont, CyKive / CyFold (et CySkalyr / CySokl pour le paquet de CyKive)
  sont cherchés dans le préfixe frère de la plateforme : `build/install`, `build/install-linux` ou
  `build/install-android-<abi>`. `scripts/validate.py` installe dans `build/validate-install`.

- Instrumentation CyInsightLib optionnelle du VFS, des archives, I/O et assets ; CLI `--trace`, sessions communes avec l’hôte et compilation par défaut sans runtime.

- Manuel complet anglais/français, lecteur hors ligne CyDoc 0.2.0 et intégration à l'installation CMake.
- Table optionnelle de hachages par page dans `.cypak` : vérification des plages, blocs et vues sans copie, avec compatibilité v1.
- `AsyncIoQueue::writeFile` / `writeFileAsync`, écritures atomiques sur workers et télémétrie `bytesWritten`.
- Événement `FileChangeKind::Overflow` sur win32, inotify et FSEvents.
- Rechargement des dépendants en cascade, mise à jour des `.meta` à chaud, refus des cycles/types incompatibles et rescan par empreinte après débordement.
- Index d'éviction LRU par catégorie et chargements XXH64 par `memcpy`.
- Noms temporaires uniques pour les écritures concurrentes de `LocalDirMount`.
- Avertissements stricts clang-cl, test APK Android et suffixe `d` des bibliothèques Debug.

## 0.1.0 — 29 novembre 2026

Première implémentation complète des jalons 0 à 4 :

- **M0 :** paquet CMake, `Status`/`Result`, XXH64, UUID v4/v5, chemins validés, montages disque/mémoire et VFS prioritaire.
- **M1 :** format `.cypak` v1, archives déterministes, déduplication, alignement, lectures par plage et sans copie, codecs par blocs, patchs/tombstones et CLI.
- **M2 :** annulation, file I/O à quatre priorités, futures, télémétrie, watchers natifs/polling/simulés et assets d'APK Android.
- **M3 :** métadonnées et registre UUID, graphe de dépendances, handles générationnels, budgets mémoire, éviction LRU et rechargement atomique.
- **M4 :** suites de régression, mesures, exemples, scripts, ponts optionnels et notes d'intégration.

Une modification incompatible du format impose un nouvel octet de version du magic
ou un nouvel en-tête pour `# cypakyr-meta 1`.
