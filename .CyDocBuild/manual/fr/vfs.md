---
id: vfs
title: Système de fichiers virtuel
description: Résoudre des chemins portables dans les dossiers, archives, zones mémoire et assets Android.
section: Manuel
parent: overview
order: 30
sourceRevision: 2
previous: tracing
next: archives
---

## Chemins et fournisseurs {#paths}

Un `VirtualPath` est un chemin UTF-8 absolu et sensible à la casse, avec des séparateurs `/`, comme `/game/textures/stone.cytex`. Les antislashs sont normalisés ; les segments `.` et séparateurs internes doublés sont supprimés. Un segment `..` est toujours refusé. Les chemins UNC, préfixes de lecteurs, caractères de contrôle, séquences UTF-8 invalides, noms de périphériques Windows et segments terminés par un point ou une espace sont aussi refusés. Les séquences avec `%` restent littérales, sans décodage d'URL.

Les limites sont de 1024 octets par chemin, 255 par segment et 64 segments. Les montages vérifient à nouveau les chemins relatifs. `LocalDirMount` refuse par défaut les liens symboliques qui sortent de sa racine.

| Fournisseur | Usage |
| --- | --- |
| `LocalDirMount` | Fichiers de développement et dossiers inscriptibles |
| `PakArchiveMount` | Archives immuables de base, de DLC et de patchs |
| `MemoryMount` | Fichiers procéduraux et contenu temporaire |
| `AndroidApkMount` | Assets d'APK via le gestionnaire d'assets Android |

## Priorités des couches {#priorities}

| Couche | Priorité |
| --- | --- |
| `MountPriorities::Base` | 0 |
| `MountPriorities::Dlc` / `Patch` | 100 |
| `MountPriorities::Mod` | 200 |
| `MountPriorities::DevLocal` | 1000 |

La recherche va de la priorité la plus haute à la plus basse ; à égalité, le dernier montage gagne. Le premier fichier trouvé est retenu. Une tombstone arrête la recherche avec `NotFound` et masque les couches inférieures ; un mod de priorité supérieure peut réintroduire le chemin.

Utilisez `mount("/game", backend, priority)` et conservez le `MountId` renvoyé pour `unmount(id)`. Les changements de montage publient une table immuable ; les lectures en cours gardent leur ancienne table en vie. `providers(path)` affiche les couches contributrices. `list()` fusionne les enfants des répertoires et masque les tombstones.

## Lectures et écritures {#reads}

`readAll(path)` renvoie un `ByteBuffer`. `readRange(path, ByteRange{offset, size})` exige que toute la plage soit dans le fichier. `readInto(path, offset, destination)` remplit la mémoire fournie et peut renvoyer moins d'octets en fin de fichier.

`VfsConfig::maxReadAllSize` vaut 2 Gio par défaut et borne les lectures avec allocation. Utilisez `readInto` ou de petites plages asynchrones pour les gros contenus. Vérifiez chaque `Status` ou `Result` avant d'accéder à sa valeur.

`write()` choisit le fournisseur inscriptible de plus haute priorité couvrant le chemin. Les montages d'archives sont en lecture seule. `LocalDirMount` permet le remplacement atomique d'un fichier entier par un fichier temporaire unique suivi d'un renommage. Il n'existe pas d'API d'écriture par plage. Voir [les écritures asynchrones](doc:streaming#writes).

## Changements natifs {#native}

`nativePath()` expose un emplacement natif lorsqu'il existe. `virtualPathsFromNative()` convertit un fichier disque modifié en tous les chemins virtuels qu'il fournit. Le [gestionnaire d'assets](doc:assets#reload) relie cette conversion et `FileWatcher` au rechargement à chaud.
