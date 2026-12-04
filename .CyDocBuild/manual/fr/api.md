---
id: api
title: Contrats de l'API publique
description: Choisir les en-têtes et modules et gérer valeurs, erreurs et durées de vie.
section: Référence
parent: overview
kind: api
order: 80
sourceRevision: 2
previous: assets
next: format
---

## Modules et inclusions {#modules}

| Cible | En-têtes publics | Rôle |
| --- | --- | --- |
| `CyPakyr::Vfs` | `core/`, `vfs/`, `io/`, `pak/PakReader.h`, `pak/PakCompressor.h` | Statuts, hachage, UUID, sources d'octets, montages, lectures, ordonnancement et watchers |
| `CyPakyr::Packer` | `pak/PakWriter.h` | Création d'archives, patchs et `diffPaks` |
| `CyPakyr::Assets` | `assets/` | Registre, métadonnées, handles, chargeurs et budgets |
| `CyPakyr::CyPakyr` | `CyPakyr.h` | Cible globale et en-tête commun |

Les en-têtes sont relatifs à `<cypakyr/...>`. Les cibles des ponts optionnels exposent `bridges/CyFoldBridge.h` et `bridges/CyKiveBridge.h` ; leurs en-têtes sont installés uniquement si ces ponts sont activés.

## Erreurs et valeurs {#errors}

`Status::ok()` ou sa conversion booléenne indique la réussite. `code()` donne l'`ErrorCode` stable ; `toString()` fournit le diagnostic. `Result<T>` contient une valeur ou un statut d'échec. Vérifiez-le avant `value()`, un déréférencement ou `operator->`. Déplacez la valeur pour transférer sa propriété.

Les principaux codes comprennent `NotFound`, `InvalidPath`, `PathTraversal`, `Corrupt`, `ChecksumMismatch`, `Truncated`, `Unsupported`, `LimitExceeded`, `Busy`, `Cancelled`, `DependencyCycle`, `DependencyFailed`, `TypeMismatch` et `OutOfBudget`. Voir [les remèdes](doc:troubleshooting#errors).

## Signatures de fichiers et d'archives {#files}

```cpp
Result<MountId> Vfs::mount(std::string_view mountPoint,
    std::shared_ptr<IMount> backend, MountPriority priority, std::string name = {});
Result<ByteBuffer> Vfs::readAll(std::string_view path) const;
Result<ByteBuffer> Vfs::readRange(std::string_view path, ByteRange range) const;
Status Vfs::write(const VirtualPath& path, ByteSpan data);
std::optional<std::size_t> PakReader::find(std::string_view relPath) const noexcept;
Result<ByteBuffer> PakReader::readAll(std::size_t index,
    std::uint64_t maxSize = ~0ull) const;
Status PakReader::verifyAll() const;
```

Les chemins de montage sont absolus ; ceux des entrées d'archive sont relatifs. Un `ByteRange` contient un décalage et une taille en octets. Les buffers possèdent leurs octets ; les spans et vues de chaînes des entrées exigent que le lecteur ou les données propriétaires restent en vie. Gardez les archives mappées immuables. Les pages [VFS](doc:vfs), [archives](doc:archives) et [I/O](doc:streaming) expliquent les surcharges et les contrats des opérations.

## Threads et propriété {#threads}

Les méthodes du VFS et les lecteurs d'archives immuables permettent les accès concurrents. Les callbacks asynchrones s'exécutent sur les threads de l'exécuteur de la file d'E/S (son propre `ThreadIoExecutor`, ou l'`IIoExecutor` de l'hôte : CyPakyr ne démarre alors aucun thread). Les surveillances de fichiers n'ont pas de thread ; `poll()` ramasse leurs événements. La finalisation des assets et le traitement des complétions appartiennent au thread principal. Le décodage d'un chargeur peut s'exécuter simultanément pour plusieurs assets. Les handles comptent les références ; `get()` renvoie un instantané partagé immuable. Consultez [le cycle de vie des assets](doc:assets#handles) avant de libérer les gestionnaires ou d'implémenter le nettoyage GPU.
