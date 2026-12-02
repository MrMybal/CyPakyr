# CyPakyr — Historique des versions

## État actuel et limites

La bibliothèque porte la version **0.1.0**, avec les évolutions en cours ci-dessous.
Le format d'archive reste **.cypak v1**. Le lecteur documentaire utilise séparément
**CyDoc 0.2.0**. Cette distribution contient les sources à compiler.

- Le backend FSEvents de macOS reste à valider sur une machine macOS.
- Clang sous Linux hors Android n'a pas de campagne enregistrée dans le projet.
- Les codecs CyFold et les métadonnées CyKive nécessitent leurs ponts optionnels, désactivés par défaut.
- XXH64 détecte la corruption ; les archives ne proposent ni chiffrement ni signature cryptographique.
- Aucun décodeur de textures, de maillages ou de sons ni backend GPU n'est fourni.
- Après un débordement du watcher, les sources résidentes sont rescannées ; les métadonnées nécessitent un nouveau `scanMeta` explicite.

Les problèmes peuvent être signalés dans le [suivi GitHub](https://github.com/MrMybal/CyPakyr/issues).
Il n'existe pas de liste publiée de tickets corrigés par version.

## Évolutions en cours après 0.1.0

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
