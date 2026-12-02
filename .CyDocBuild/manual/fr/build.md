---
id: build
title: Compilation et intégration
description: Compiler la bibliothèque C++20 et utiliser les cibles CMake installées.
section: Manuel
parent: overview
order: 20
sourceRevision: 2
previous: quickstart
next: tracing
---

## Prérequis {#requirements}

Utilisez CMake 3.24+, un compilateur C++20 et Ninja pour les préréglages fournis. Sous Windows, lancez-les dans un terminal développeur Visual Studio x64. Les scripts Python peuvent trouver Visual Studio 2022 et préparer son environnement ; ils nécessitent Python 3.10+. La compilation par défaut ne demande aucun paquet C++ tiers et ne télécharge rien pendant la configuration.

## Compiler et installer {#build}

```sh
git clone https://github.com/MrMybal/CyPakyr.git
cd CyPakyr
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release
ctest --preset windows-msvc-release
cmake --install build/windows-msvc-release --prefix build/install
```

Sous Linux/macOS, utilisez `unix-release`. Les backends doivent être validés sur le système cible. Vous pouvez aussi utiliser le script :

```sh
python scripts/build.py --config Release --tests --examples --cli --werror --test-after-build --install-prefix build/install
```

L'installation inclut les en-têtes, bibliothèques, fichiers CMake et le dossier généré `Documentation/` lorsqu'il est présent. Les bibliothèques Debug portent le suffixe `d` ; faites correspondre la configuration de l'application à celle de la bibliothèque.

## Consommer le paquet {#consume}

```cmake
find_package(CyPakyr 0.1 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE CyPakyr::CyPakyr)
```

Transmettez le préfixe d'installation par `CMAKE_PREFIX_PATH`. Pour lier moins de modules, choisissez `CyPakyr::Vfs`, `CyPakyr::Packer` et/ou `CyPakyr::Assets`. Incluez `<cypakyr/CyPakyr.h>` ou les en-têtes publics individuels.

## Options et ponts {#options}

| Option CMake | Rôle |
| --- | --- |
| `CYPAKYR_TRACE` | [Instrumentation CyInsightLib](doc:tracing) optionnelle, désactivée par défaut |
| `CYPAKYR_BUILD_CLI` / `CYPAKYR_BUILD_EXAMPLES` | Compiler la CLI / les trois exemples |
| `CYPAKYR_BUILD_TESTS` / `CYPAKYR_BUILD_MEASUREMENTS` | Suites de régression / mesures de performance |
| `CYPAKYR_WARNINGS_AS_ERRORS` | Traiter les avertissements comme des erreurs |
| `CYPAKYR_SANITIZE_ADDRESS` / `CYPAKYR_SANITIZE_THREAD` | Configuration de sanitiseur prise en charge par le compilateur |
| `CYPAKYR_ENABLE_CYFOLD` | Pont optionnel de compression CyFold |
| `CYPAKYR_ENABLE_CYKIVE` | Pont optionnel de métadonnées binaires CyKive |

Les deux ponts sont désactivés par défaut (`OFF`). Activez-les lorsque leurs paquets CMake sont disponibles ; fournissez leurs préfixes d'installation par `CMAKE_PREFIX_PATH`. Ils sont indépendants de CyDoc et du lecteur du manuel.

Pour Android, lancez `python scripts/build_android.py --help` pour les arguments de NDK, d'ABI et de niveau d'API. `AndroidApkMount` utilise l'`AAssetManager` de l'application. Conservez les assets `.cypak` non compressés dans l'APK pour les lectures directes sur descripteur de fichier ; sinon, le flux d'asset de repli est utilisé.
