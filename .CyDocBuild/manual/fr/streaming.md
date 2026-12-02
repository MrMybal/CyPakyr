---
id: streaming
title: Entrées-sorties asynchrones et changements de fichiers
description: Planifier les lectures et écritures, annuler le travail et réagir aux changements natifs.
section: Manuel
parent: overview
order: 60
sourceRevision: 1
previous: cli
next: assets
---

## Planifier une lecture par plage {#reads}

`AsyncIoQueue` exécute les opérations VFS sur des workers. Les priorités sont `Critical`, `High`, `Normal` et `Background`, avec un ordre FIFO dans chaque niveau. Les valeurs par défaut sont deux workers, 65536 requêtes en attente et des morceaux de lecture de 1 Mio.

```cpp
auto io = std::make_shared<cypakyr::AsyncIoQueue>(vfs);
auto parsed = cypakyr::VirtualPath::parse("/game/tiles.bin");
if (parsed) {
    auto future = io->readRangeAsync(parsed.value(), {0, 4096},
                                    cypakyr::IoPriority::High);
    auto result = future->take();
    if (result.status) { /* utiliser result.data */ }
}
```

Ici, `vfs` est un `shared_ptr<Vfs>` existant qui contient le fichier. `take()` bloque ; utilisez `ready()` ou la variante `readRange()` avec callback pour laisser l'appelant continuer. Appelez `take()` une seule fois. Une plage hors limites échoue au lieu d'être tronquée silencieusement.

Les callbacks sont appelés exactement une fois par requête acceptée, sur un worker et sans verrou de la file. Ils peuvent soumettre d'autres requêtes, mais ne doivent pas appeler les API graphiques du thread principal. La soumission peut échouer avec `Busy` si `maxPending` est dépassé. La variante avec future renvoie alors une future d'erreur déjà prête.

## Annulation et arrêt {#cancel}

Transmettez un jeton `CancelToken::create()` puis appelez son `cancel()`, ou utilisez `io->cancel(requestId)`. Les lectures vérifient l'annulation avant l'exécution et entre les morceaux. Une requête acceptée puis annulée reçoit toujours une complétion `Cancelled`. `pause()` suspend le dépilage ; `resume()` le reprend. `waitIdle()` bloque jusqu'à disparition du travail en attente et en cours, y compris pendant une pause. `shutdown()` annule les requêtes en attente, les termine et attend les workers.

## Écriture de fichiers entiers {#writes}

`writeFile()` et `writeFileAsync()` transfèrent un `ByteBuffer` possédé vers le montage inscriptible de plus haute priorité. `LocalDirMount` peut remplacer atomiquement un fichier entier avec des noms temporaires uniques. L'annulation est possible avant le début ; une fois commencée, l'écriture se termine comme une opération entière. Avec plusieurs workers, attendez explicitement une écriture avant de soumettre une lecture qui en dépend. La télémétrie indique les requêtes soumises/terminées/échouées/annulées, les octets lus/écrits, le débit et les percentiles de latence.

## Surveillance des fichiers {#watchers}

`createFileWatcher()` choisit win32, inotify, FSEvents ou polling selon la disponibilité. Configurez les racines avant d'activer le rechargement des assets. Les événements sont temporisés et fusionnés ; `poll()` est non bloquant. `MockFileWatcher` permet des tests déterministes de l'application.

La perte de notifications natives produit `FileChangeKind::Overflow`. Le gestionnaire d'assets compare alors les empreintes des sources résidentes ; un `scanMeta` explicite est nécessaire pour récupérer les événements de métadonnées manqués. Voir [le rechargement à chaud](doc:assets#reload).
