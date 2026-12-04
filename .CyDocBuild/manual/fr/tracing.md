---
id: tracing
title: Débogage avec CyInsightLib
description: Capturer les durées, métriques I/O et erreurs de CyPakyr dans la session commune de l'application.
section: Manuel
parent: build
order: 25
sourceRevision: 2
previous: build
next: vfs
---

## Activer l'instrumentation {#build}

L'option `CYPAKYR_TRACE` instrumente l'implémentation de CyPakyr, CLI comprise, sans modifier ses en-têtes publics ni instrumenter les sources des dépendances. Elle est indépendante de l'optimisation et désactivée par défaut (`OFF`). La compilation par défaut ne nécessite ni en-têtes CyInsightLib, ni runtime, ni accès réseau ; arguments de suivi et portées sont supprimés à la compilation.

```sh
python scripts/build.py --build-dir build/trace --config RelWithDebInfo --cli --trace
```

L'option CMake équivalente est `-DCYPAKYR_TRACE=ON`. CMake réutilise d'abord une cible `CyInsightLib::CyInsightLib` fournie par l'hôte, puis cherche un paquet CyInsightLib 0.1.1 installé. Sinon, il récupère l'étiquette `v0.1.1` (révision `bc844721f2c1be0d037cc506be4f7d0d921329a4`) du dépôt GitHub public. Avec `FETCHCONTENT_FULLY_DISCONNECTED=ON`, rien n'est téléchargé : fournissez le paquet ou indiquez une copie locale par `FETCHCONTENT_SOURCE_DIR_CYINSIGHTLIB`.

Pour compiler hors ligne, fournissez le paquet commun par `CMAKE_PREFIX_PATH`, ou définissez `FETCHCONTENT_SOURCE_DIR_CYINSIGHTLIB` vers une copie de cette révision. `CYPAKYR_TRACE_FETCH=OFF` exige une cible ou un paquet existant. Le runtime récupéré est partagé ; ses tests et exemples sont désactivés. Son paquet est installé une seule fois avec une installation autonome instrumentée de CyPakyr. Avec `add_subdirectory`, l'installation de CyPakyr est désactivée par défaut ; utilisez `CYPAKYR_INSTALL=ON` uniquement si les exports correspondants de la dépendance sont aussi prévus.

## Capturer une commande CLI {#cli}

```sh
build/trace/cypakyr_cli pack Content base.cypak --trace pack.cytrace
build/trace/cypakyr_cli verify base.cypak --trace verify.cytrace
```

Ajoutez `.exe` au programme sous Windows. La commande démarre une session uniquement si `--trace` est fourni, ferme ses portées de mesure puis arrête la session. Si la capture ne peut pas démarrer, un avertissement est affiché et la commande s'exécute quand même. Une compilation sans instrumentation refuse explicitement `--trace`. Une commande instrumentée lancée sans `--trace` ne crée pas de capture.

La sortie utilise le format `.cytrace` de CyInsightLib pour vos outils de lecture de traces. Conservez les captures localement lorsque nécessaire : elles contiennent les emplacements des sources et peuvent inclure des chemins de fichiers dans les diagnostics. `*.cytrace` est exclu de Git par défaut.

## Laisser l'application hôte gérer la session {#host}

Les bibliothèques CyPakyr ne créent aucune session et n'ouvrent aucun fichier de trace. L'application lie la **même** cible activée `CyInsightLib::CyInsightLib` et pilote `cyi::Session`. Pour un paquet CyPakyr instrumenté installé, `find_package(CyPakyr CONFIG REQUIRED)` résout aussi CyInsightLib ; le paquet expose `CyPakyr_TRACE` pour décrire son mode de compilation.

```cpp
#include <cypakyr/CyPakyr.h>
#include <CyInsightLib/CyInsight.hpp>
#include <iostream>

int main() {
    cyi::Session session;
    cyi::Config config;
    config.file = "application.cytrace";
    std::string error;
    if (!session.Start(config, error)) std::cerr << error << '\n';
    {
        CYI_SCOPE("Application content");
        auto memory = std::make_shared<cypakyr::MemoryMount>();
        auto added = memory->addFile("hello.txt", "Hello");
        auto vfs = std::make_shared<cypakyr::Vfs>();
        auto mounted = vfs->mount("/", memory, cypakyr::MountPriorities::Base);
        if (added && mounted) {
            cypakyr::AsyncIoQueue io(vfs);
            auto path = cypakyr::VirtualPath::parse("/hello.txt");
            if (path) (void)io.readFileAsync(path.value())->take();
            io.shutdown();
        }
    }
    session.Stop();
}
```

Liez l'application à `CyPakyr::CyPakyr` et `CyInsightLib::CyInsightLib`. Gardez des ABI, architectures, configurations et runtimes C/C++ compatibles. Déployez un seul runtime partagé par processus pour des DLL/plugins, à côté de la CLI sous Windows ou via les chemins de chargement prévus sous Linux/Android. N'intégrez jamais des runtimes statiques indépendants dans plusieurs modules partagés.

`session.Read()` fournit les instantanés en direct ; appelez-le depuis le contrôle ou l'overlay, hors du travail mesuré. Avec `background_thread=false`, appelez explicitement `Pump()`. Fermez les portées, détruisez les gestionnaires d'assets et attendez les producteurs I/O avant `Stop()` et avant le déchargement des modules instrumentés. Ne gérez jamais une session dans `DllMain` ni dans un destructeur statique de DLL. Voir le [guide d'intégration CyInsightLib](https://github.com/MrMybal/CyInsightLib/blob/main/docs/Integration.md).

## Mesures disponibles {#measurements}

| Domaine | Mesures |
| --- | --- |
| VFS et montages | Montage/démontage, résolution, lectures entières/par plage/vers buffer, listes et écritures |
| Archives | Ouverture/validation, vérification des pages/blocs, lectures entières/par plage/mappées, vérification, écriture et création de patchs |
| Workers I/O | Soumission, exécution, callbacks, attente et arrêt ; nom de thread `CyPakyr.IO` |
| Métriques I/O | Requêtes soumises/terminées/échouées/annulées, octets lus/écrits et latence en ms |
| Assets | Acquisition, traitement des complétions, décodage, finalisation, rechargement, collecte et éviction |
| Registre et métadonnées | Ordre des dépendances, recherche de cycles, scan et encodage/décodage des métadonnées |
| Diagnostics | Échecs I/O et marqueurs de débordement des watchers |

Les sites utilisent le préfixe `CyPakyr.`. Les détails internes des dépendances restent hors de ces mesures, même si leur exécution contribue à la durée d'une opération CyPakyr qui les appelle. Dimensionnez les buffers de session selon la charge et consultez les compteurs d'événements perdus avant d'interpréter une capture.
