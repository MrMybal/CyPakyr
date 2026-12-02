---
id: cli
title: Outil d'archives en ligne de commande
description: Créer, vérifier, inspecter, comparer, patcher et extraire des fichiers .cypak.
section: Manuel
parent: archives
order: 50
sourceRevision: 1
previous: archives
next: streaming
---

## Lancer l'outil {#run}

Activez `CYPAKYR_BUILD_CLI=ON` ou utilisez le préréglage Release. Lancez `cypakyr_cli` depuis le dossier de compilation (avec `.exe` sous Windows), ou ajoutez ce dossier au chemin de recherche des commandes. Sans commande, il affiche son usage et renvoie 2. Une réussite renvoie 0 ; un échec d'opération renvoie 1.

## Créer et inspecter {#pack}

```sh
cypakyr_cli pack Content base.cypak
cypakyr_cli verify base.cypak
cypakyr_cli info base.cypak
cypakyr_cli list base.cypak
```

`pack` inclut récursivement les fichiers ordinaires. `--prefix P` ajoute un préfixe relatif dans l'archive, `--align N` choisit l'alignement des blobs et `--no-dedup` désactive la déduplication. Utilisez un alignement en puissance de deux ne dépassant pas 1 Mio. Placez les archives de sortie hors du dossier d'entrée pour éviter de les inclure dans une création ultérieure. Les noms non portables provoquent une erreur, sans renommage silencieux.

## Créer un patch {#patch}

```sh
cypakyr_cli patch UpdatedContent patch1.cypak --base base.cypak
cypakyr_cli patch NextContent patch2.cypak --base base.cypak --base patch1.cypak
```

Chaque dossier source représente **l'arbre complet du contenu souhaité**. Un fichier absent devient une tombstone. Répétez `--base` dans l'ordre d'application, de la base au patch le plus récent. `--align N` est aussi disponible.

## Comparer et extraire {#extract}

```sh
cypakyr_cli diff old.cypak new.cypak
cypakyr_cli unpack base.cypak ExtractedContent
```

`diff` indique les chemins ajoutés, supprimés, modifiés et identiques entre deux archives individuelles. `unpack` extrait une archive individuelle. Utilisez les montages VFS pour obtenir la vue effective de la base et des patchs ; voir [les règles de superposition](doc:vfs#priorities).
