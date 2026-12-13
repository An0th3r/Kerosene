# Extras (0.14.2) : aide

Menu principal > **Extras**. Tous les interrupteurs sont coupés à chaque lancement du jeu.

## Touches, menu fermé

| Fonction      | Touche                          |
|---------------|---------------------------------|
| Gravity gun   | maintenir `G`, relâcher = lancer |
| Boost         | maintenir `E` au volant         |
| Drift         | `Maj` + `A` / `D` au volant     |

Les touches sont lues par leur code Windows (`A`, `D`, `G`, `E`). Elles ne sont pas encore modifiables.

## Bâtiments

Le jeu n'offre au menu aucune fonction pour déverrouiller une porte. À la place :

- **Portes fantômes** : l'objet devant vous perd sa collision, puis la reprend quand vous êtes passé.
- **Traverser** : vous déplace de 2 ou 5 m vers l'avant. Sauvegardez avant : on peut tomber sous le décor.
- **Maisons de Jason et Lucia** : leurs positions ne sont pas dans la liste des lieux. Allez-y une fois et enregistrez.

## Fichiers (dossier `mods\Kerosene`)

Une **course** (`race1.txt` à `race5.txt`), un point par ligne, `x y z` :

```text
-5403.5 1158.0 8.2
-5380.0 1201.4 8.3
```

Une **scène** (`scene1.txt` à `scene5.txt`), un objet par ligne :

```text
clé x y z rotX rotY rotZ figé collision visible opacité nom
```

Un **profil** (`profile1.txt` à `profile3.txt`), `page|interrupteur` :

```text
player|God Mode
player|Never Wanted
```

**Maison** (`home_jason.txt`, `home_lucia.txt`) : une ligne `x y z`.

**Radio** : déposez vos `.mp3` ou `.wav` dans `mods\Kerosene\radio` (créé au premier essai).

## Pour développer : ajouter une ligne à une page

Dans `src/extras.cpp`, une action et un interrupteur s'écrivent ainsi :

```cpp
ui::get(fun)
    .action("Say Hello", "Shows a message.", [] { util::notify("Hello"); })
    .toggle("My Effect", &g_myEffect, "What it does, in one sentence.")
    .noSave();  // off again at the next game start
```

Ce qui doit attendre le jeu (créer un véhicule ou un PNJ) part dans un travail :

```cpp
jobs::post("Spawning", [] {
    const uint64_t key = util::modelKey("tempesta");
    if (!game::loadModel(key, 3000)) return;
    Vehicle v;
    game::createVehicle(key, game::offset(game::me(), 0.f, 6.f, 0.f), 0.f, &v);
    game::releaseModel(key);
});
```

Chaque texte affiché a besoin d'une ligne dans `data/locales/en-US.ini` et `fr-FR.ini`
(`text.<FNV-1a 64 du texte anglais>`). Vérification : `python tools/validate_locales.py`.

## En cas de problème

Envoyez `mods\ViceHook.log` et dites quelle ligne du menu vous avez utilisée.

## 0.14.3 : activités, caméras, confort

| Page | Ce qu'elle fait |
| --- | --- |
| Activities | Survie, chasse à l'homme, contrats (élimination, escorte), taxi, livraisons, guerre de gangs, purge. Une seule à la fois ; « Stop Activity » retire tout. |
| Cameras and Driving | Caméra cinématique, relecture de trajet, score de cascade, ralenti, départ canon, statistiques. |
| Search and Comfort | Recherche, options récentes, annuler la dernière création, panique, dispositions du menu. |

- **Touche panique :** aucune par défaut. La choisir dans Réglages > Raccourcis, ligne « Panic: All Off ».
- **Relecture de caméra :** activer la caméra libre, se placer, « Add Camera Point » ; recommencer, puis « Play Camera Path ».
- **Départ canon :** à l'arrêt, maintenir accélérateur et frein, puis lâcher le frein.
- **Records :** `Kerosene\records.txt`.

Exemple, ajouter une activité dans `src/activities.cpp` :

```cpp
void startDuel() {
    begin(Kind::Hit);  // retire l'activité précédente
    spawn(kBoss[0], around(game::coords(game::me()), 10.f, 15.f), 0, 0, [](const Ped& p) {
        g_boss = p;
        g_stage = 1;
        engine::ped::fight(toHandle(p), toHandle(game::me()));
    });
}
```

## Ajouts 0.14.5

- **Super coup de poing** (Extras > Fun) : ce que vous frappez à la main est projeté.
- **Tornade** (Extras > Chaos) : un tourbillon qui avance et soulève ce qu'il touche. À désactiver pour l'arrêter.
- **Full Upgrade** (Véhicule > Modifications) : les meilleures pièces du véhicule, version du jeu 1.0.2.1.
- **Entraînement** (Joueur > Jason & Lucia > Training Levels) : force, cardio et concentration.
- **Repères de la carte** (Visuels > Map ESP) : se téléporter au plus proche, le marquer comme fait
  (`Kerosene\map_done.txt`).
