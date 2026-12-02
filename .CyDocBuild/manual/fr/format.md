---
id: format
title: Format .cypak v1
description: Structure binaire, intégrité, blocs compressés et règles de compatibilité.
section: Référence
parent: archives
order: 90
sourceRevision: 1
previous: api
next: troubleshooting
---

## Structure {#layout}
Toutes les valeurs entières sont **little-endian**. Les constantes sont définies dans
`cypakyr/pak/PakFormat.h`.

```text
[0, 48)               En-tête
[48, indexOffset)     Région de données : chaque blob démarre sur un multiple de dataAlignment (4096 par défaut),
                      remplissage par des zéros ; un contenu identique n'est stocké qu'une fois (déduplication)
[indexOffset, EOF)    Index = préambule (32 o) | entrées (N × 64 o) | blocs (B × 16 o) | table de chaînes (S o)
                      | hachages de pages (P × 8 o, optionnels : flag PageHashes)
```

L'index se termine **exactement** à la fin du fichier (octets en trop = archive refusée).

## En-tête (48 octets) {#header}

| Offset | Taille | Champ | Description |
| --- | --- | --- | --- |
| 0 | 8 | `magic` | `"CYPAKYR\x01"` (le dernier octet est la version majeure du format) |
| 8 | 4 | `entryCount` | nombre d'entrées de l'index |
| 12 | 4 | `dataAlignment` | puissance de deux ≤ 1 MiB (défaut 4096 : DMA, `mmap`, DirectStorage) |
| 16 | 8 | `indexOffset` | début de l'index (≥ 48) |
| 24 | 8 | `indexSize` | taille de l'index ; `indexOffset + indexSize == taille du fichier` |
| 32 | 4 | `flags` | bit 0 = **Patch** (archive incrémentale pouvant contenir des tombstones) ; bit 1 = **PageHashes** (table de hachage par page en fin d'index) |
| 36 | 4 | `headerChecksum` | 32 bits de poids faible de XXH64(en-tête avec ce champ à 0) |
| 40 | 8 | `indexChecksum` | XXH64 (graine 0) de tout l'index |

## Préambule d'index (32 octets) {#preamble}

| Offset | Taille | Champ |
| --- | --- | --- |
| 0 | 4 | `entryRecordSize` = 64 |
| 4 | 4 | `blockRecordSize` = 16 |
| 8 | 4 | `blockCount` |
| 12 | 4 | `stringTableSize` |
| 16 | 8 | `baseIndexChecksum` — pour un patch : `indexChecksum` de la couche contre laquelle il a été calculé |
| 24 | 4 | `pageSize` — granularité des hachages de pages (puissance de deux, 512 o … 1 MiB) ; 0 sans flag PageHashes |
| 28 | 4 | `pageHashCount` — `ceil(indexOffset / pageSize)` (0 si `indexOffset == 48`) ; 0 sans flag PageHashes |

## Entrée (64 octets) {#entries}

| Offset | Taille | Champ | Règles |
| --- | --- | --- | --- |
| 0 | 8 | `pathHash` | `pathHash64(path)` = XXH64(path, graine `0x435950414B595221`) |
| 8 | 4 | `pathOffset` | dans la table de chaînes |
| 12 | 4 | `pathLength` | > 0 ; chemin relatif canonique UTF-8 (`a/b/c`, voir VirtualPath) |
| 16 | 8 | `dataOffset` | multiple de `dataAlignment` ; 0 si `storedSize == 0` |
| 24 | 8 | `storedSize` | octets sur disque |
| 32 | 8 | `originalSize` | octets décompressés |
| 40 | 8 | `contentHash` | XXH64 (graine 0) du contenu **décompressé** |
| 48 | 4 | `compressorId` | 0 = StoredRaw ; 0x100–0xFFFF = CyFold ; ≥ 0x10000 = application |
| 52 | 4 | `flags` | bit 0 = **Tombstone** (archives Patch uniquement, champs de données à 0) |
| 56 | 4 | `blockSize` | 0 pour StoredRaw ; sinon puissance de deux dans [4 KiB, 16 MiB] |
| 60 | 4 | `firstBlock` | index du premier bloc de l'entrée dans la table des blocs |

Les entrées sont **triées strictement par ordre d'octets** de `path` (pas de doublon) : recherche en O(log N),
listing de répertoire par préfixe, et archive déterministe.

### StoredRaw (id 0)
`storedSize == originalSize`, pas de table de blocs : l'entrée est contiguë, lisible en zéro-copie
(`PakReader::mappedView`) et par plage directe (`ReadRange` = un seul `pread`/`memcpy`).

### Compression par blocs (`IPakCompressor`) {#blocks}
Le contenu est découpé en blocs indépendants de `blockSize` (64 KiB par défaut, la limite des codecs CyFold).
`blockCount = ceil(originalSize / blockSize)` blocs consécutifs à partir de `firstBlock` :

| Offset | Taille | Champ |
| --- | --- | --- |
| 0 | 8 | `offset` relatif à `dataOffset` |
| 8 | 4 | `storedSize` (> 0) |
| 12 | 4 | `flags` : bit 0 = **Raw** (bloc incompressible stocké tel quel, `storedSize` = taille du bloc) |

Un `ReadRange` ne lit et ne décompresse que les blocs qui chevauchent la plage demandée.

## Hachages de pages (vérification de `ReadRange`) {#pages}
Avec le flag **PageHashes** (activé par défaut, `PakWriteOptions::pageHashSize = 4096`), l'index se termine par
un XXH64 (8 octets, little-endian) par page de la région de données. La page *i* couvre les octets du fichier
`[max(i × pageSize, 48), min((i + 1) × pageSize, indexOffset))` : l'en-tête est exclu et les pages restent
alignées sur les offsets absolus, donc une tuile de 4 Ko alignée ne touche qu'une page.

* Toute lecture (`ReadRange` StoredRaw, blocs compressés avant décompression, `mappedView`) vérifie les pages
  qu'elle touche ; une page vérifiée est mémorisée (les archives montées sont immuables). `verifyAll` revérifie
  toutes les pages, remplissage compris.
* Coût : 8 octets d'index par page (0,2 % à 4 Ko) ; `pageHashSize = 0` supprime la table.
* `PakOpenOptions::verifyPages = false` désactive la vérification côté lecteur.
* Compatibilité : c'est une extension du format v1 (même magic `"CYPAKYR\x01"`). Les archives sans le flag
  (CyPakyr 0.1.0 initial) restent lisibles telles quelles ; les champs 24–31 du préambule y valent 0, comme avant.

## Déterminisme
Mêmes fichiers d'entrée ⇒ mêmes octets, quel que soit l'ordre d'insertion ou l'OS : tri canonique, remplissage par
zéros, aucun horodatage, codecs déterministes, index aligné sur 16 octets après la dernière donnée.

## Déduplication
Clé = (`contentHash`, `originalSize`, `compressorId`), confirmée **octet par octet** (immunité aux collisions XXH64).
Les entrées dédupliquées partagent `dataOffset`, `storedSize` et `firstBlock`.

## Patch Paks incrémentaux
`PakWriter::makePatchAgainst(layers)` reçoit l'ensemble **complet** de la nouvelle version et le compare à la vue
effective des couches (`base`, `patch1`, …, appliquées dans l'ordre, tombstones comprises) :

* fichier identique (même hash + taille) → retiré du patch ;
* fichier nouveau ou modifié → conservé ;
* fichier absent de la nouvelle version → **tombstone**.

Monté au-dessus des couches (priorité 100+), le patch reproduit exactement la nouvelle version : une tombstone
arrête la résolution du VFS (`NotFound`) et masque l'entrée dans les listings ; un mod (200) peut réintroduire le
fichier. Les patchs se chaînent (`baseIndexChecksum` identifie la couche précédente).

## Validation à l'ouverture (avant toute allocation non bornée) {#validation}
Magic, checksum d'en-tête, flags connus, alignement, `entryCount ≤ maxEntryCount`, `indexOffset/indexSize` bornés
par la **taille réelle** du fichier, `indexSize ≤ maxIndexSize`, puis lecture de l'index et vérification XXH64,
tailles d'enregistrements, cohérence des sections, bornes de la table de chaînes, chemins canoniques sans traversal,
`pathHash`, tri strict, bornes données/blocs, cohérence StoredRaw/tombstones, `originalSize ≤ maxEntrySize`.
Table de pages : taille valide et nombre exact de pages, sinon `Corrupt` (champs non nuls sans flag inclus).
À la lecture : chaque plage est vérifiée par ses pages, `readAll` vérifie en plus le XXH64 du contenu ; les codecs
valident leurs flux (entrée non fiable).
