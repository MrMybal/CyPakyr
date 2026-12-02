<table width="100%">
  <tr>
    <td width="300" align="left" valign="top">
      <a href="Documentation/Documentation.html#/fr/overview">Manuel (HTML local)</a><br>
      <a href="https://github.com/MrMybal/CyPakyr">Dépôt</a><br><br>
      <sub>README</sub><br>
      <a href="README.md">English</a> · <a href="README.fr.md">Français</a>
    </td>
    <td width="400" align="center" valign="middle">
      <strong>CyPakyr</strong><br><sub>C++20 · VFS · .cypak · Assets</sub>
    </td>
    <td width="300" align="right" valign="top">
      <p><sub>Licence de la bibliothèque</sub><br><a href="LICENSE"><strong>MIT</strong></a></p>
      <p><sub>Version</sub><br><a href="VERSION.fr.md"><strong>0.1.0 + évolutions en cours</strong></a><br><strong>EN DÉVELOPPEMENT</strong></p>
      <p><a href="https://github.com/MrMybal/CyPakyr/archive/refs/heads/main.zip">Télécharger les sources</a><br><sub>Backends Windows · Linux · Android</sub></p>
    </td>
  </tr>
</table>

<h1 align="center">CyPakyr</h1>

La couche autonome de fichiers et de données de Cyngine, pour les moteurs de jeu et outils de contenu en C++20. Lisez des chemins virtuels depuis des dossiers, la mémoire, des archives ou des assets d'APK Android ; planifiez le streaming et gérez les assets typés par UUID.

> **EN DÉVELOPPEMENT · Bibliothèque 0.1.0**
>
> Les sources incluent des évolutions après la version 0.1.0. Consultez les [notes de version et limites connues](VERSION.fr.md). Le format d'archive reste v1 ; la documentation utilise le lecteur distinct CyDoc 0.2.0.

## Utiliser CyPakyr

Montez le contenu de base, les DLC, patchs, mods et dossiers de développement sur une même racine virtuelle. Les priorités choisissent le fichier visible ; les tombstones des patchs masquent le contenu supprimé. Créez des archives `.cypak` avec la CLI ou `PakWriter`, lisez uniquement les plages nécessaires et fournissez vos chargeurs de textures, maillages ou sons.

- **VFS :** chemins UTF-8 portables, rejet des traversées de chemin, lectures concurrentes et tables de montage en copie à l'écriture.
- **Archives :** sortie déterministe, déduplication, alignement de 4 Kio, lectures mappées/positionnelles, codecs par blocs et patchs incrémentaux.
- **Intégrité :** sommes de contrôle du contenu et hachages de pages optionnels pour les plages ; XXH64 détecte la corruption sans authentification cryptographique.
- **Entrées-sorties asynchrones :** quatre priorités, annulation, futures/callbacks, écritures de fichiers entiers et télémétrie.
- **Assets :** registre UUID, handles générationnels, dépendances, budgets mémoire, éviction LRU et rechargement atomique avec propagation aux dépendants.
- **Changements de fichiers :** backends win32, inotify, FSEvents et polling, ainsi qu'un watcher simulé déterministe. macOS reste à valider.

Activez le [suivi CyInsightLib](Documentation/Documentation.html#/fr/tracing) optionnel avec `CYPAKYR_TRACE=ON` ou `scripts/build.py --trace`. La CLI accepte `--trace capture.cytrace` ; les applications hôtes contrôlent leur session commune. Seules les sources de CyPakyr sont instrumentées. La compilation par défaut reste indépendante de ce runtime de diagnostic.

---

## Installation

Compilez les sources avec **CMake 3.24+**, un **compilateur C++20** et **Ninja** pour les préréglages. La bibliothèque C++ par défaut n'a aucune dépendance tierce et ne télécharge rien pendant la configuration. Les scripts nécessitent Python 3.10+ ; Node.js sert uniquement à régénérer le manuel.

Après clonage ou extraction, ouvrez [Documentation/Documentation.html](Documentation/Documentation.html#/fr/overview) depuis votre copie locale. Conservez son dossier `DocData/` à côté. Le lecteur anglais/français fonctionne sans serveur ; la visionneuse de fichiers GitHub n'exécute pas ce manuel HTML.

## Sources et compilation

```sh
git clone https://github.com/MrMybal/CyPakyr.git
cd CyPakyr
```

Dans un terminal développeur Visual Studio x64 sous Windows :

```sh
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release
ctest --preset windows-msvc-release
cmake --install build/windows-msvc-release --prefix build/install
```

Utilisez `unix-release` sous Linux/macOS, avec validation sur cible nécessaire pour macOS. Le script portable peut préparer Visual Studio automatiquement :

```sh
python scripts/build.py --config Release --tests --examples --cli --werror --test-after-build
```

Consommez un paquet installé en ajoutant son préfixe à `CMAKE_PREFIX_PATH` :

```cmake
find_package(CyPakyr 0.1 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE CyPakyr::CyPakyr)
```

Les cibles individuelles sont `CyPakyr::Vfs`, `CyPakyr::Packer` et `CyPakyr::Assets`. Les ponts optionnels `CYPAKYR_ENABLE_CYFOLD` et `CYPAKYR_ENABLE_CYKIVE` restent sur `OFF` par défaut. Voir le [guide d'intégration](Documentation/Documentation.html#/fr/build), les [exemples](examples/) et les [options CMake](CMakeLists.txt).

---

## Licence

CyPakyr utilise la [licence MIT](LICENSE). Copyright © 2026 MrMybal CyberAlien.

| Bibliothèque · source | Licence · conditions | Utilisation / périmètre |
| --- | --- | --- |
| Bibliothèque C++ CyPakyr | [MIT](LICENSE) | Exécution principale ; aucune bibliothèque C++ tierce obligatoire |
| [CyInsightLib 0.1.0](https://github.com/MrMybal/CyInsightLib) | [Notice MIT](third_party/licenses/CyInsightLib.txt) | Runtime partagé de diagnostic optionnel, uniquement avec `CYPAKYR_TRACE=ON` |
| [CyDoc 0.2.0](https://github.com/MrMybal/CyDoc) | [Notice MIT](Documentation/DocData/licenses/cydoc.txt) | Génération de documentation et lecteur hors ligne distribué |
| [Marked](https://github.com/markedjs/marked) | [Notice MIT](Documentation/DocData/licenses/marked.txt) | Compilation du Markdown pendant la génération |
| [PrismJS](https://github.com/PrismJS/prism) | [Notice MIT](Documentation/DocData/licenses/prismjs.txt) | Coloration du code pendant la génération |
| [esbuild](https://github.com/evanw/esbuild) | [Notice MIT](Documentation/DocData/licenses/esbuild.txt) | Outil de génération documentaire et exécutable de plateforme |

La chaîne documentaire est épinglée séparément dans `.CyDocBuild/`. Conservez les notices complètes distribuées avec le lecteur. CyFold/CyKive sont des intégrations externes optionnelles ; conservez les conditions fournies avec ces paquets si vous les activez.

## Références

- [Manuel anglais](Documentation/Documentation.html#/en/overview) · [Manuel français](Documentation/Documentation.html#/fr/overview)
- [Notes de version](VERSION.fr.md) · [Suivi des problèmes](https://github.com/MrMybal/CyPakyr/issues)
- [Dépôt source](https://github.com/MrMybal/CyPakyr) · [Notes d'intégration](docs/ConsumerHandoff.md)

<details>
<summary><strong>AI Usage</strong></summary>

- [Guide du manuel et de l'intégration pour les agents](Documentation/DocAI.md)

</details>
