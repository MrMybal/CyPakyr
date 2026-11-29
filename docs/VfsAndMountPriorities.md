# VFS, montages et priorités

## Chemins virtuels (`VirtualPath`)
Forme canonique : UTF-8, séparateur `/`, toujours absolue (`/game/meshes/ship.cyprisme`), sans `/` final, sensible à
la casse. `\` est accepté en entrée et converti. Les segments `.` et les séparateurs doublés sont supprimés.

**Rejeté systématiquement** (et revérifié par chaque montage, défense en profondeur) :

| Entrée | Code |
| --- | --- |
| tout segment `..` (même s'il resterait « à l'intérieur ») | `PathTraversal` |
| octet nul, caractères de contrôle, `:` (lettres de lecteur, flux NTFS, schémas d'URL), `< > " \| ? *` | `InvalidPath` |
| préfixes UNC / réseau (`//serveur`, `\\?\`) | `InvalidPath` |
| UTF-8 invalide ou surlong (`C0 AE` = `.` déguisé), surrogates | `InvalidPath` |
| segment finissant par `.` ou espace, noms de périphériques Windows (`CON`, `NUL.txt`, `COM1`…) | `InvalidPath` |
| chemin > 1024 octets, segment > 255, profondeur > 64 | `InvalidPath` |

`%2e%2e` n'est jamais décodé : c'est un nom de fichier littéral et inoffensif.

## Montages (`IMount`)

| Backend | Usage | Notes |
| --- | --- | --- |
| `LocalDirMount` | dossiers de dev, mods sur disque, éditeur | chemins revalidés ; liens symboliques sortant de la racine refusés (`allowSymlinkEscape=false`) ; écriture atomique (fichier temporaire + rename) en option |
| `PakArchiveMount` | `.cypak` (base, DLC, patchs) | lecture `mmap`/`pread`, tombstones, XXH64 par entrée |
| `MemoryMount` | tests, contenu procédural, téléchargements | thread-safe |
| `AndroidApkMount` | `assets/` d'un APK via `AAssetManager` | compilé seulement pour Android ; `openApkAssetByteSource` permet d'ouvrir un `.cypak` stocké non compressé dans l'APK et de le lire par `pread` sur le descripteur de l'APK |

Toutes les lectures sont concurrentes et sans curseur partagé.

## Résolution par priorité

```text
priorité   1000 DevLocal   dossier de travail de l'éditeur (gagne toujours)
            200 Mod        mods utilisateur
            100 Patch/DLC  patch_1_2.cypak (tombstones possibles), dlc_*.cypak
              0 Base       base.cypak
```

* Montages parcourus par priorité décroissante, puis du plus récent au plus ancien à priorité égale.
* Le premier montage qui contient le **fichier** gagne.
* Un montage qui porte une **tombstone** pour ce chemin arrête la recherche : `NotFound`, même si une couche
  inférieure possède encore le fichier.
* `Vfs::list` fusionne les répertoires de tous les montages (les noms masqués par tombstone disparaissent) ; un point
  de montage imbriqué (`/engine/shaders`) apparaît comme un sous-répertoire de ses parents.
* `Vfs::providers(path)` montre la pile de couches qui fournissent un chemin (débogage des mods).

## Concurrence
`mount`/`unmount` publient une nouvelle table immuable (copy-on-write). Une lecture en cours garde l'ancienne table
vivante via `shared_ptr` : démonter un DLC pendant le streaming ne crée jamais de pointeur pendant.

## Limites d'allocation
`VfsConfig::maxReadAllSize` (2 GiB par défaut) borne `readAll`/`readRange` ; pour les gros contenus utilisez
`readInto` (buffer appelant) ou `AsyncIoQueue::readRange`.

## Hot-reload : du fichier natif au chemin virtuel
`IMount::relativeFromNative` + `Vfs::virtualPathsFromNative(native)` traduisent un événement `FileWatcher` en
chemins virtuels (tous les montages `LocalDir` qui couvrent ce fichier).
