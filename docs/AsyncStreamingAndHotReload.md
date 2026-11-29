# Streaming asynchrone et hot-reload

## `AsyncIoQueue`

```cpp
auto io = std::make_shared<AsyncIoQueue>(vfs, AsyncIoQueueConfig{/*workerCount*/ 4});
auto token = CancelToken::create();
io->readRange(path, ByteRange{mip0Offset, mip0Size}, IoPriority::Critical,
              [](IoResult& r) { /* thread worker */ }, token);
token.cancel(); // la caméra a bougé
```

* **4 priorités** : `Critical` > `High` > `Normal` > `Background`, FIFO à l'intérieur d'un niveau.
* **ReadRange** : lit uniquement `[offset, offset+size)` (page 17 d'un `.cyprisme`, Mip-0 ou tuile SVT d'un `.cytex`),
  sans lire ni décompresser le reste du fichier. Exécution concurrente sur `workerCount` threads.
* **Annulation** : `CancelToken` (vérifié au moment du dépilement et entre deux chunks de `chunkSize`, 1 MiB par
  défaut) ou `cancel(id)` (immédiat : la requête passe en tête et sa complétion `Cancelled` est livrée même si la
  file est en pause). **Chaque requête acceptée reçoit exactement un callback** (succès, erreur ou `Cancelled`) : pas
  de fuite, pas de complétion perdue — y compris à `shutdown()`/destruction.
* **Backpressure** : au-delà de `maxPending` requêtes en attente, la soumission échoue avec `Busy`.
* **Intégrité** : depuis une archive, chaque plage lue est vérifiée par la table de hachage par page, et une
  lecture de fichier entier par le XXH64 du contenu (`ChecksumMismatch`).
* **Écritures** : `writeFile` / `writeFileAsync` écrivent un fichier entier sur un worker, via le montage inscriptible
  de plus haute priorité (écriture atomique fichier temporaire + rename pour `LocalDirMount`, noms temporaires
  uniques entre écrivains concurrents). Annulables tant qu'elles n'ont pas commencé, jamais à moitié.
  Sur un seul worker, l'ordre de soumission donne la cohérence lecture-après-écriture.
* **Futures** : `readFileAsync` / `readRangeAsync` renvoient un `IoFuture` (`wait`, `waitFor`, `take`).
* **Pause / reprise** : `pause()`, `resume()`, `startPaused` (ordonnancement déterministe en test).
* **Télémétrie** (`telemetry()`) : soumis / terminés / échoués / annulés, octets lus, débit MB/s (temps worker
  effectif), latences p50 / p99 / max (fenêtre glissante de 4096 requêtes), file d'attente et requêtes en vol.

Les callbacks s'exécutent sur un worker, sans aucun verrou de la file : ils peuvent soumettre d'autres requêtes.
Une exception levée par un callback est absorbée (le worker survit).

## `FileWatcher`

| Backend | Plateforme | Mécanisme |
| --- | --- | --- |
| `win32` | Windows | `ReadDirectoryChangesW` overlapped, un thread par dossier ; la première lecture est armée **dans** `watch()` (aucun changement postérieur à `watch()` n'est perdu) |
| `inotify` | Linux, Android | un thread, `poll()` + pipe d'arrêt, surveillance récursive ajoutée à la volée |
| `fsevents` | macOS | FSEvents (événements fichier) sur une dispatch queue série |
| `polling` | partout | instantanés périodiques (taille + date) — repli portable |
| `MockFileWatcher` | tests | événements injectés, horloge avancée manuellement : 100 % déterministe |

`createFileWatcher()` choisit le backend natif (repli `polling`). Quand l'OS perd des notifications (buffer
`ReadDirectoryChangesW` saturé / `ERROR_NOTIFY_ENUM_DIR`, `IN_Q_OVERFLOW`, FSEvents `MustScanSubDirs`), le watcher
émet un événement **`Overflow`** pour la racine concernée. Les événements sont **débouncés** (100 ms par
défaut) par chemin et fusionnés : `Added+Modified = Added`, `Added+Removed = rien` (fichier temporaire),
`Removed+Added = Modified` (sauvegarde atomique des éditeurs), `*+Removed = Removed`. `poll()` est non bloquant et
renvoie les événements triés par chemin.

> Les backends `inotify` (Linux/WSL et Android/Quest 3) et `win32` sont testés ; `fsevents` est compilé uniquement
> sur macOS et n'a pas pu être exécuté dans cet environnement (voir `Validation.md`).

## Hot-reload atomique (AssetManager)

```text
éditeur sauvegarde hero.png ─► FileWatcher (debounce 100 ms) ─► Vfs::virtualPathsFromNative
  ─► AssetRegistry::findByPath ─► relecture AsyncIoQueue (High) ─► decodeOnWorker dans un objet temporaire
  ─► pollCompleted (thread principal) : finalizeOnMain ─► échange atomique dans le slot existant
  ─► version()++ ─► onAssetReloaded(uuid, Ok)
```

* Le handle reste le même (même id, même génération) : aucune référence à mettre à jour.
* Les instantanés déjà obtenus par `get()` restent valides (l'ancienne version meurt avec son dernier
  `shared_ptr`) ; un lecteur concurrent voit l'ancienne **ou** la nouvelle version, jamais un état intermédiaire.
* Sauvegarde invalide (décodage/finalisation en échec) : l'ancienne version reste en place, les abonnés reçoivent
  l'erreur. Corriger le fichier relance le chargement d'un asset en état `Failed`.
* Événements `Removed` ignorés (la dernière bonne version reste en mémoire).
* Rafales coalescées : une relecture en vol + un nouvel événement ⇒ une seule relecture supplémentaire.
* **Cascade** : après le rechargement réussi d'un asset, les assets résidents qui en dépendent sont rechargés à
  leur tour (transitivement), et leur `finalizeOnMain` voit la nouvelle dépendance
  (`AssetManagerConfig::reloadDependents`, activé par défaut).
* **`.meta` à chaud** : un `<asset>.meta` modifié ou ajouté met à jour le registre (type, catégorie, dépendances,
  propriétés) puis recharge l'asset s'il est résident ; les nouvelles dépendances sont chargées, les anciennes
  libérées. Un `.meta` invalide (sauvegarde partielle) est ignoré ; un `.meta` qui créerait un cycle est refusé
  (registre restauré, abonnés notifiés `DependencyCycle`) ; un changement de type est refusé (`TypeMismatch`).
* **Débordement** : sur `Overflow`, l'AssetManager compare chaque asset résident à l'empreinte (taille + date) de
  sa source prise juste avant sa lecture, et recharge ceux qui ont changé.
