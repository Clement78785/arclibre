# ArcLibre pour Android (APK)

L'APK affiche la même application qu'en ligne, mais :

- **fonctionne hors ligne** : l'application web (index.html, app.js, app.css, icônes, polices) est intégrée à l'APK ;
- **pilote la machine par une liaison USB série native** (CH340, CP210x, FTDI, PL2303 et cartes CDC : Arduino, STM32/grblHAL, ESP32/FluidNC, RP2040), au lieu de WebUSB / Web Serial, peu fiables ou absents sous Android ;
- garde l'écran allumé pendant une découpe, enregistre les fichiers DXF et G-code là où vous choisissez, ouvre l'appareil photo pour scanner un croquis ;
- propose de s'ouvrir quand on branche la carte de la machine (et peut mémoriser l'autorisation USB) ;
- **pilote aussi la machine en WiFi** (module ESP32, voir `esp32/README.md` : choix Câble USB / WiFi dans l'onglet Machine) : la connexion à la carte est liée au WiFi seul, le reste de l'appli (mises à jour) garde les **données mobiles** ;
- **se met à jour à distance**, de deux façons.

## Les mises à jour à distance

| Ce qui change | Comment c'est publié | Ce qui se passe sur le téléphone |
|---|---|---|
| L'interface (app.js, app.css, index.html…) | Comme aujourd'hui : on change `VERSION` dans `sw.js` et `gr` dans `app.js`, puis on fusionne dans `main` (GitHub Pages). | L'appli vérifie au démarrage puis toutes les 30 min, télécharge la nouvelle version, et recharge la page **à la fin de la découpe** si une découpe est en cours. Aucune installation à confirmer. |
| L'appli Android elle-même (dossier `android/`) | Fusion dans `main` : GitHub Actions construit l'APK et publie une « release » `android-vN`. | L'appli affiche « Nouvelle version d'ArcLibre — Installer ». Android demande une confirmation (et, la première fois, l'autorisation d'installer des applis). |

Sécurités :

- une nouvelle interface n'est utilisée que si **tous** ses fichiers ont été reçus et que `app.js` porte bien le même numéro que `sw.js` ;
- si une interface téléchargée ne démarre pas (page bloquée par une erreur), l'appli revient d'elle-même à l'interface intégrée à l'APK au bout de 20 s, et ignore cette version ;
- rien n'est rechargé ni proposé pendant une découpe ;
- sans Internet, l'appli démarre avec la dernière version reçue (ou celle de l'APK).

Paramètres → Appareil affiche les versions installées et un bouton « Rechercher une mise à jour ».

## Mise en place (une seule fois)

Les mises à jour de l'APK doivent toutes être signées avec **la même clé**, sinon Android refuse de les installer par-dessus. La clé est gardée dans les secrets du dépôt GitHub :

1. Sur GitHub : dépôt → **Settings** → **Secrets and variables** → **Actions** → **New repository secret**.
2. Créez `ANDROID_KEYSTORE_BASE64` : le contenu du fichier `keystore.b64` fourni (une seule longue ligne).
3. Créez `ANDROID_KEYSTORE_PASSWORD` : le mot de passe fourni.
4. Gardez une copie de `arclibre-signature.p12` et du mot de passe en lieu sûr : si la clé est perdue, il faudra désinstaller puis réinstaller l'appli (les réglages seront perdus).

Sans ces secrets, GitHub Actions construit quand même un APK d'essai (onglet **Actions** → dernière exécution « APK Android » → artefact `ArcLibre-apk`), mais ne publie rien.

## Première installation

1. Sur le téléphone, ouvrez <https://github.com/Clement78785/arclibre/releases/latest> et téléchargez `ArcLibre.apk`.
2. Ouvrez le fichier ; Android demande d'autoriser le navigateur à installer des applis : acceptez.
3. Branchez la machine avec un câble OTG, ouvrez ArcLibre, onglet Machine → Connecter → acceptez l'accès USB (cochez « Toujours ouvrir… » pour ne plus être sollicité).

Les réglages et matériaux de la version web (Chrome) ne sont pas repris : l'APK a son propre stockage.

## Publier une nouvelle version de l'APK à la main

Onglet **Actions** → « APK Android » → **Run workflow** sur `main`.

## Construire sur un ordinateur

Android Studio (ou le SDK Android + JDK 17), puis dans ce dossier :

```
./gradlew assembleRelease
```

L'APK (signé avec la clé de débogage sans les variables `ARCLIBRE_KEYSTORE` et `ARCLIBRE_KEYSTORE_PASSWORD`) est dans `app/build/outputs/apk/release/`.
