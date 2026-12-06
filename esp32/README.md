# Module Wi-Fi ArcLibre (ESP32)

Apple n'autorise pas les applis d'iPhone à piloter un adaptateur USB série. Le module Wi-Fi contourne le problème : un ESP32 (environ 5 €) est relié à la carte GRBL par ses broches série. Il crée un réseau Wi-Fi et **héberge lui-même l'appli ArcLibre**.

Deux façons de l'utiliser :

- **Appli Android (APK)** : rejoindre le réseau Wi-Fi **ArcLibre** (mot de passe `arclibre`, à changer), puis dans ArcLibre :
  onglet Machine → **WiFi** → adresse `192.168.4.1` → **Connecter la machine**. L'appli lie sa connexion à la carte au
  Wi-Fi seul : **les données mobiles restent utilisées pour Internet** (mises à jour…), même quand le réseau de la carte
  n'a pas d'accès à Internet. Le choix **Câble USB / WiFi** se fait dans l'onglet Machine et est mémorisé.
- **iPhone, ordinateur, navigateur** : rejoindre le réseau **ArcLibre**, puis ouvrir **http://192.168.4.1** (l'appli est
  hébergée par le module). Sur iPhone : Partager → « Sur l'écran d'accueil » pour avoir une icône. Onglet Machine → **Connecter**.

Aucun accès à Internet n'est nécessaire pour découper.

> Pourquoi deux modes : un navigateur n'a pas le droit d'ouvrir une connexion WebSocket non chiffrée (`ws://`) depuis une page
> `https` (GitHub Pages). D'où la page hébergée par le module (en `http`). Dans l'APK, la liaison WiFi est faite par du code
> natif (TCP port 23), qui peut aussi choisir le bon réseau quand les données mobiles sont actives.

## SculpFun S9 et autres cartes avec un ESP32 déjà soudé

Si votre carte GRBL possède déjà un ESP32 (module métallique « ESP-WROOM-32 » ou « ESP32 »), inutile d'en acheter un :
on remplace simplement son programme. Trois points dépendent de **votre** carte, à vérifier :

1. **L'ESP32 est-il relié à la liaison série de GRBL ?** Sur une carte prévue pour le WiFi, ses broches RX/TX sont déjà
   câblées sur celles du microcontrôleur GRBL. Sinon, il faut deux fils (voir « Câblage »). La page **/module** a un
   bouton **Détecter le câblage** : il essaie les paires de broches usuelles et garde celle où GRBL répond.
2. **Accès pour la première écriture du programme** : il faut atteindre `TX0`/`RX0` (GPIO1/GPIO3), `IO0`, `EN` et la
   masse de l'ESP32 (pastilles, connecteur ou broches du module), et brancher un **adaptateur USB-série 3,3 V** (CP2102,
   CH340 3,3 V, FT232…). Le connecteur USB de la carte ne sert en général qu'à GRBL, pas à l'ESP32.
   À l'écriture : adaptateur `TX → RX0`, `RX → TX0`, `GND → GND` ; `IO0` à la masse pendant la mise sous tension ;
   alimentez l'ESP32 par la carte **ou** par l'adaptateur, pas les deux.
3. **Niveaux de tension** : voir « Câblage » (le TX 5 V de GRBL ne doit jamais arriver directement sur l'ESP32).

Envoyez une photo de la carte (recto, zone de l'ESP32) pour vérifier ces points avant de souder ou d'écrire quoi que ce soit.

## Matériel (si vous ajoutez un ESP32 DevKit)

- Une carte **ESP32 DevKit** (ESP32-WROOM-32, 30 ou 38 broches).
- Deux résistances : 1 kΩ et 2 kΩ (ou 2,2 kΩ).
- Des fils Dupont femelle-femelle.

## Câblage

La carte GRBL 3 axes (ATmega328P + puce USB CH340) communique en série 5 V sur les broches **TX** et **RX** de l'ATmega (D1 et D0 d'un Arduino Uno). Selon les cartes, elles sont accessibles :
- sur le connecteur 4 broches du boîtier de commande hors ligne (*offline controller*), souvent marqué `5V GND TX RX` ;
- sinon sur un connecteur marqué `TX` / `RX` ;
- sur Arduino Uno + shield CNC : broches D0 (RX) et D1 (TX).

| Carte GRBL | | ESP32 |
|---|---|---|
| TX (D1) | → résistance 1 kΩ → | GPIO16 (RX2, par défaut) |
| | GPIO16 → résistance 2 kΩ → GND | |
| RX (D0) | ← | GPIO17 (TX2, par défaut) |
| GND | — | GND |
| 5V | → | VIN (5V) |

Les deux résistances forment un pont diviseur qui ramène le 5 V de la carte GRBL à 3,3 V pour l'ESP32. L'ESP32 n'accepte pas le 5 V sur ses broches : **ne pas les oublier**. Dans l'autre sens, le 3,3 V de l'ESP32 est bien compris par l'ATmega.

Si votre câblage utilise d'autres broches de l'ESP32, réglez-les (ou détectez-les) sur la page **/module**, rubrique « Liaison avec la machine ».

**Débranchez le câble USB de la carte GRBL** quand vous utilisez le module : la puce USB occupe la même ligne RX.

Plasma : la torche émet de fortes perturbations. Gardez les fils courts, éloignez le module du câble de torche et de la pince de masse, et placez-le si possible dans un boîtier métallique relié à la masse (avec l'antenne qui dépasse ou un boîtier plastique à distance).

## Première installation du programme (une fois, depuis un ordinateur)

0. (Carte avec ESP32 intégré : voir plus haut pour le branchement de l'adaptateur USB-série.)
1. Téléchargez `ArcLibre-ESP32-complet.bin` depuis la page des versions du dépôt (release `esp32-vN`).
2. Avec **Chrome ou Edge sur ordinateur**, ouvrez <https://espressif.github.io/esptool-js/>.
3. Branchez l'ESP32 en USB, touchez **Connect** et choisissez son port. Si la connexion échoue, maintenez le bouton **BOOT** de l'ESP32 pendant qu'elle s'établit.
4. Dans *Flash Address*, mettez `0x0`, choisissez le fichier, puis **Program**.
5. Débranchez l'ESP32 puis câblez-le à la carte GRBL.

## Mises à jour

- **L'appli** : ArcLibre signale quand une nouvelle version est en ligne. Ouvrez Paramètres → Appareil → **Module Wi-Fi**, puis touchez « Mettre à jour l'appli depuis Internet ». Le téléphone doit avoir Internet à ce moment-là, de deux façons possibles :
  - données mobiles actives ;
  - module relié au Wi-Fi de l'atelier (voir plus bas).

  Les fichiers sont tous reçus et vérifiés avant de remplacer l'ancienne version.
- **Le programme du module** : téléchargez `ArcLibre-ESP32-programme.bin` (release `esp32-vN`) sur le téléphone, puis sur la page http://192.168.4.1/module, section « Programme du module ». Ce n'est jamais possible pendant une découpe.

La page **/module** est intégrée au programme : elle reste accessible même si les fichiers de l'appli sont abîmés, et permet de les retélécharger.

## Wi-Fi de l'atelier (facultatif)

Sur la page /module, entrez le nom et le mot de passe de votre réseau Wi-Fi. Le module s'y connecte, tout en gardant son propre réseau « ArcLibre ». Le téléphone peut alors rester sur votre Wi-Fi habituel (avec Internet) et ouvrir **http://arclibre.local**.

## Sécurité

- **Changez le mot de passe du réseau « ArcLibre »** (page /module) : toute personne qui le rejoint peut piloter la machine.
- Une seule appli à la fois pilote la machine : la dernière connectée.
- Valable pour le WebSocket comme pour la liaison TCP de l'APK (silence de plus de 4 s pendant un mouvement = liaison perdue).
- Si l'appli se déconnecte pendant un mouvement (écran verrouillé, Wi-Fi coupé, page rechargée, autre appareil connecté), le module met la machine en pause, puis la réinitialise 1,5 s plus tard. La torche est coupée, et il faut refaire la prise d'origine.
- Pendant une découpe : gardez l'écran du téléphone allumé et l'appli au premier plan. Sur iPhone, Safari coupe la connexion quand l'écran se verrouille.

## Limites de cette version

- Sur iPhone, l'appli servie par le module n'est pas gardée hors ligne par Safari. Ce n'est pas gênant, puisqu'on est de toute façon connecté au module pour découper.
- Les réglages et matériaux sont propres à l'adresse utilisée : 192.168.4.1 et arclibre.local ont chacune les leurs. Ils sont aussi distincts de ceux de la version GitHub Pages.

## Détails techniques

- Liaison GRBL : UART2, 115200 bauds, GPIO16 (RX) et GPIO17 (TX) par défaut ; réglables et détectables sur /module.
- Liaison TCP (appli Android) : port 23, octets transmis tels quels (`?`, `!`, `~`, `0x18` compris). Un seul pilote à la fois,
  WebSocket ou TCP : le dernier connecté remplace l'autre.
- Appli : http, port 80. Les fichiers sont dans la mémoire LittleFS (1,375 Mo) et servis compressés en gzip.
- Liaison série relayée : WebSocket `ws://<module>:81/`, en trames binaires dans les deux sens.
- Construction : `pip install platformio`, puis dans `esp32/` : `python tools/prepare_data.py && pio run -t upload && pio run -t uploadfs`.
