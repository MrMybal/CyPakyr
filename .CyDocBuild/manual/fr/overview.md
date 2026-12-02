---
id: overview
title: CyPakyr
description: Fichiers, archives, streaming et assets UUID pour les applications C++20.
section: Manuel
order: 0
sourceRevision: 2
previous:
next: quickstart
---

## Objectif {#purpose}

CyPakyr est la couche autonome de fichiers et de données de Cyngine. Les moteurs et outils l'utilisent pour accéder au contenu par un système de fichiers virtuel, créer des archives `.cypak` déterministes, lire des plages d'octets et gérer des assets par UUID. La compilation C++20 par défaut repose sur la bibliothèque standard et les API du système, sans paquet C++ tiers.

L'application fournit ses chargeurs de textures, de maillages et de sons. CyPakyr gère les fichiers, les dépendances, l'ordonnancement et la durée de vie ; il ne décode pas lui-même ces formats et ne transfère pas les ressources vers le GPU.

## Choisir un parcours {#workflows}

| Objectif | Guide |
| --- | --- |
| Lire un fichier virtuel | [Premier programme](doc:quickstart) |
| Compiler et consommer le paquet CMake | [Compilation et intégration](doc:build) |
| Superposer dossiers, contenu de base, patchs et mods | [Système de fichiers virtuel](doc:vfs) |
| Créer, inspecter, vérifier ou patcher une archive | [Archives](doc:archives), [CLI](doc:cli) |
| Charger sans bloquer et annuler le travail devenu inutile | [Entrées-sorties asynchrones](doc:streaming) |
| Charger les dépendances et recharger les fichiers modifiés | [Gestion des assets](doc:assets) |
| Consulter les contrats publics | [Référence de l'API](doc:api), [format d'archive](doc:format) |
| Capturer les durées CPU et métriques I/O | [Suivi CyInsightLib](doc:tracing) |
| Diagnostiquer un échec | [Dépannage](doc:troubleshooting) |

## Circulation des données {#data-flow}

```diagram
{"type":"flow","title":"Lecture du contenu","description":"Les entrées-sorties asynchrones optionnelles résolvent les chemins virtuels à travers le VFS.","nodes":[{"id":"app","label":"Application","x":0,"y":0},{"id":"io","label":"AsyncIoQueue","x":240,"y":0},{"id":"vfs","label":"VFS et montages","x":480,"y":0}],"edges":[{"from":"app","to":"io","label":"Lire ou charger"},{"from":"io","to":"vfs","label":"Chemin virtuel"}]}
```

Le VFS choisit le fournisseur de plus haute priorité : dossier, mémoire, archive ou asset d'APK Android. Le gestionnaire d'assets ajoute les handles typés, les dépendances, les budgets mémoire et le rechargement à chaud au-dessus des entrées-sorties asynchrones.

## Version et licence {#version}

La bibliothèque porte la version **0.1.0**, avec des évolutions en cours décrites dans le fichier `VERSION.fr.md` du dépôt. Le format majeur des archives reste **v1**. Le lecteur du manuel est généré avec **CyDoc 0.2.0**, un composant distinct.

CyPakyr utilise la licence MIT. Conservez sa licence et les notices du lecteur de documentation lors d'une redistribution. Les ponts optionnels CyFold et CyKive sont désactivés par défaut. Voir [les limites des plateformes](doc:troubleshooting#limits).
