---
id: archives
title: Archives et patchs
description: Créer des archives déterministes, vérifier les plages et produire des patchs incrémentaux.
section: Manuel
parent: overview
order: 40
sourceRevision: 1
previous: vfs
next: cli
---

## Créer une archive {#create}

`PakWriter` accepte la mémoire, des fichiers disque lus à l'écriture ou un arbre de dossiers. Les chemins sont des noms relatifs canoniques. L'ordre d'insertion ne change pas le résultat : les chemins sont triés, le remplissage est nul et aucun horodatage n'est enregistré. La compression exige aussi des codecs déterministes.

```cpp
cypakyr::Status createArchive() {
    cypakyr::PakWriter writer;
    auto added = writer.addDirectory("Content");
    if (!added) return added;
    auto written = writer.writeToFile("base.cypak");
    return written ? cypakyr::Status::success() : written.status();
}
```

Les valeurs par défaut sont un alignement des blobs de 4096 octets, `StoredRaw`, la déduplication et des hachages de pages de 4096 octets. La déduplication compare le hachage, la taille originale et le codec, puis confirme l'égalité octet par octet. `writeToMemory()` permet de traiter du contenu généré.

## Lire et vérifier {#read}

`PakReader::open()` valide l'en-tête, l'index et les bornes. `find(relativePath)` renvoie un indice d'entrée optionnel à transmettre à `readAll(index)`, `readRange(index, offset, destination)` ou `mappedView(index)`.

`mappedView()` exige un contenu `StoredRaw` mappé en mémoire ; gardez le lecteur en vie pendant l'utilisation de sa vue. Les autres sources et les entrées compressées renvoient `Unsupported` pour l'accès sans copie. Les lectures par plage décompressent uniquement les blocs concernés.

Les hachages vérifient chaque page touchée lorsqu'une table est présente et que `verifyPages` est activé. Les pages vérifiées sont mémorisées : les archives montées doivent rester immuables. `readAll()` vérifie aussi le hachage du contenu décompressé par défaut ; `verifyAll()` revérifie les entrées et les pages. Les anciennes archives sans table ne permettent pas cette vérification des plages. XXH64 détecte la corruption ; il ne fournit ni authentification cryptographique ni chiffrement.

## Compression {#compression}

`IPakCompressor` est une interface de codec interchangeable. `StoredRaw` est intégré. Les autres codecs utilisent des blocs indépendants, de 64 Kio par défaut, avec un repli brut pour les blocs incompressibles. Enregistrez les mêmes codecs dans le `PakCompressorRegistry` du lecteur et de l'écrivain. Les codecs CyFold nécessitent le pont optionnel.

## Patchs incrémentaux {#patches}

Fournissez à `makePatchAgainst(layers)` **l'ensemble complet du nouveau contenu**, et pas seulement les fichiers modifiés. Passez les couches de la base au patch le plus récent. Les fichiers identiques sont omis, les fichiers nouveaux ou modifiés restent, et les absents deviennent des tombstones.

Montez le résultat au-dessus de la base. Pour des patchs de même priorité, montez-les du plus ancien au plus récent. Une tombstone masque le fichier inférieur et son entrée de répertoire. `baseIndexChecksum` enregistre l'identité de l'index de la couche précédente ; conservez la chaîne prévue. Voir [le parcours CLI](doc:cli#patch) et [la référence du format](doc:format).
