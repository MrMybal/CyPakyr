---
id: troubleshooting
title: Dépannage et limites
description: Diagnostiquer les problèmes de montage, d'archive, de streaming, d'assets et de plateforme.
section: Manuel
parent: overview
order: 100
sourceRevision: 2
previous: format
next:
---

## Partir de l'erreur {#errors}

Journalisez `status.toString()` au niveau de l'opération en échec. N'appelez pas `Result::value()` après une erreur.

| Symptôme ou code | Vérification et remède |
| --- | --- |
| `NotFound` | Vérifiez casse, chemin virtuel absolu, préfixe de montage, priorité et tombstones avec `providers()` |
| `InvalidPath` / `PathTraversal` | Utilisez des chemins UTF-8 portables, retirez les préfixes de périphérique/lecteur et rejetez `..` dans l'entrée |
| `ChecksumMismatch`, `Corrupt`, `Truncated` | Lancez `verify` dans la CLI ; restaurez ou recréez l'archive au lieu de désactiver la vérification |
| `Unsupported` pendant une lecture compressée | Enregistrez le codec de l'archive dans le lecteur |
| `Unsupported` sur `mappedView` | Utilisez `readRange` pour une source compressée ou non mappée |
| `Unsupported` pendant une écriture | Montez un fournisseur inscriptible couvrant ce chemin virtuel |
| `LimitExceeded` | Vérifiez les tailles et bornes configurées ; utilisez de petites plages pour les gros fichiers |
| `Busy` | Réduisez les requêtes simultanées, augmentez raisonnablement la capacité ou réessayez plus tard |
| `Cancelled` | Traitez l'annulation comme terminée ; libérez les données du travail devenu inutile |
| Asset bloqué sur Loading | Appelez régulièrement `pollCompleted()` sur le thread principal et examinez les dépendances |
| `DependencyCycle` / `DependencyFailed` | Corrigez les dépendances du registre et examinez celle en échec |
| `TypeMismatch` | Faites correspondre type des métadonnées et chargeur ; le rechargement ne peut pas changer le type d'un asset résident |
| `OutOfBudget` | Libérez les handles inutilisés, collectez les assets admissibles ou augmentez le budget de la catégorie |

## Le rechargement n'apparaît pas {#reload}

Surveillez le dossier natif de développement avant `enableHotReload`. Vérifiez que le fichier modifié correspond à un chemin VFS et à un enregistrement. Traitez les complétions sur le thread principal. Un échec conserve volontairement l'ancien objet ; examinez les notifications et erreurs du handle. Après un débordement, les empreintes des sources résidentes sont comparées, tandis que les événements de métadonnées perdus nécessitent un nouveau scan explicite.

## Échec de compilation ou d'installation {#build}

Pour une erreur de `find_package`, pointez `CMAKE_PREFIX_PATH` vers le préfixe d'installation et non vers son dossier `include/`. Faites correspondre les configurations Debug/Release. Sous Windows, utilisez un environnement de compilation x64 ou le script Python. Les dépendances des ponts sont inutiles quand leurs options restent sur `OFF`.

## Limites des plateformes et formats {#limits}

Le backend FSEvents de macOS n'a pas été validé sur une machine macOS dans la campagne enregistrée du projet. Clang sous Linux est validé avec le Clang 23.1.7 du moteur Cyngine sous WSL (Ubuntu 24.04), pas encore sur une machine Linux native ; clang-cl sous Windows et le NDK Android sont des cibles distinctes. L'accès aux APK nécessite le gestionnaire natif d'assets Android et un paquetage approprié.

Les archives intégrées utilisent `StoredRaw` ; les autres compressions demandent des codecs correspondants. Aucun chiffrement, signature cryptographique, écriture partielle, décodeur de textures, décodeur de maillages ou backend GPU n'est fourni. Les archives montées immuables ne doivent pas être modifiées sur place. La version de bibliothèque, celle du format d'archive et celle du lecteur CyDoc sont des contrats distincts.
