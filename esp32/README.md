# Module Wi-Fi ArcLibre (ESP32)

Apple n'autorise pas les applis d'iPhone à piloter un adaptateur USB série. Le module Wi-Fi contourne le problème : un ESP32 (environ 5 €) est relié à la carte GRBL par ses broches série. Il crée un réseau Wi-Fi et **héberge lui-même l'appli ArcLibre**.

- iPhone, Android ou ordinateur : rejoindre le réseau Wi-Fi **ArcLibre** (mot de passe `arclibre`), puis ouvrir **http://192.168.4.1**.
- Sur iPhone : Partager → « Sur l'écran d'accueil » pour avoir une icône.
- Onglet Machine → **Connecter** : la liaison passe par le Wi-Fi.
- Aucun accès à Internet n'est nécessaire pour découper.

## Matériel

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
| TX (D1) | → résistance 1 kΩ → | GPIO16 (RX2) |
| | GPIO16 → résistance 2 kΩ → GND | |
| RX (D0) | ← | GPIO17 (TX2) |
| GND | — | GND |
| 5V | → | VIN (5V) |

Les deux résistances forment un pont diviseur qui ramène le 5 V de la carte GRBL à 3,3 V pour l'ESP32. L'ESP32 n'accepte pas le 5 V sur ses broches : **ne pas les oublier**. Dans l'autre sens, le 3,3 V de l'ESP32 est bien compris par l'ATmega.

**Débranchez le câble USB de la carte GRBL** quand vous utilisez le module : la puce USB occupe la même ligne RX.

Plasma : la torche émet de fortes perturbations. Gardez les fils courts, éloignez le module du câble de torche et de la pince de masse, et placez-le si possible dans un boîtier métallique relié à la masse (avec l'antenne qui dépasse ou un boîtier plastique à distance).

## Première installation du programme (une fois, depuis un ordinateur)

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

- Une seule appli à la fois pilote la machine : la dernière connectée.
- Si l'appli se déconnecte pendant un mouvement (écran verrouillé, Wi-Fi coupé, page rechargée, autre appareil connecté), le module met la machine en pause, puis la réinitialise 1,5 s plus tard. La torche est coupée, et il faut refaire la prise d'origine.
- Pendant une découpe : gardez l'écran du téléphone allumé et l'appli au premier plan. Sur iPhone, Safari coupe la connexion quand l'écran se verrouille.

## Limites de cette version

- Sur iPhone, l'appli servie par le module n'est pas gardée hors ligne par Safari. Ce n'est pas gênant, puisqu'on est de toute façon connecté au module pour découper.
- Les réglages et matériaux sont propres à l'adresse utilisée : 192.168.4.1 et arclibre.local ont chacune les leurs. Ils sont aussi distincts de ceux de la version GitHub Pages.

## Détails techniques

- Liaison GRBL : UART2, 115200 bauds, GPIO16 (RX) et GPIO17 (TX).
- Appli : http, port 80. Les fichiers sont dans la mémoire LittleFS (1,375 Mo) et servis compressés en gzip.
- Liaison série relayée : WebSocket `ws://<module>:81/`, en trames binaires dans les deux sens.
- Construction : `pip install platformio`, puis dans `esp32/` : `python tools/prepare_data.py && pio run -t upload && pio run -t uploadfs`.
