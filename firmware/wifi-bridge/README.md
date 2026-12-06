# Pont WiFi ESP32 pour carte GRBL (SculpFun S9 et cartes similaires)

Ce programme transforme l'ESP32 de la carte en **pont WiFi ↔ série** : ArcLibre (appli Android) parle en WiFi à
l'ESP32, qui transmet tel quel les octets à GRBL et renvoie ses réponses. Rien n'est modifié dans GRBL
(le microcontrôleur principal de la carte garde son programme d'origine).

## Ce qu'il fait

- Crée son propre réseau WiFi **`ArcLibre-XXXX`** (mot de passe par défaut `arclibre-cnc`, adresse **192.168.4.1**).
  Il peut aussi rejoindre votre WiFi de maison (ou le partage de connexion d'un téléphone) : à régler sur la page de la carte.
- Serveur **TCP port 23** (utilisé par l'appli Android) et **WebSocket port 81** (navigateur sur page http).
  Un seul client à la fois : une nouvelle connexion remplace l'ancienne.
- Les commandes temps réel de GRBL (`?`, `!`, `~`, `0x18`) passent sans modification.
- **Arrêt de sécurité** : si la liaison WiFi est perdue (ou silencieuse plus de 4 s) pendant que la machine travaille,
  le pont envoie un arrêt immédiat (soft reset `0x18`) à GRBL : torche/laser coupés, mouvements stoppés.
  Sans cela, GRBL terminerait les mouvements déjà reçus puis laisserait la torche allumée à l'arrêt.
  Désactivable sur la page de réglage (déconseillé).
- Page de réglage **http://192.168.4.1/** : WiFi, broches série, détection automatique du câblage, mise à jour du programme sans câble.

## Avant de commencer : ce qu'il faut vérifier sur la carte

Je n'ai pas pu voir la carte. Le programme est donc réglable, mais trois choses dépendent de **votre** carte :

1. **Comment l'ESP32 est relié à GRBL.** Pour que le pont fonctionne, deux broches de l'ESP32 doivent être reliées à la
   liaison série (TX/RX) du microcontrôleur GRBL (celui qui est aussi relié au connecteur USB), avec une masse commune.
   Si l'ESP32 est déjà câblé en usine, la détection automatique (voir plus bas) retrouve les broches. Sinon il faut
   deux fils.
2. **Niveaux de tension.** L'ESP32 fonctionne en 3,3 V et **n'accepte pas 5 V** sur ses entrées. Le TX 5 V de GRBL
   (ATmega) doit arriver sur le RX de l'ESP32 par un diviseur (par ex. 1 kΩ en série + 2 kΩ vers la masse) ou un
   adaptateur de niveau. Dans l'autre sens (TX ESP32 → RX ATmega), 3,3 V est lu comme un 1 logique.
3. **Comment écrire le programme dans l'ESP32 la première fois** : il faut accéder à ses broches TX/RX (ou RX0/TX0),
   à `IO0` et à `EN`/`RST` (voir plus bas). Envoyez-moi une photo de la carte si vous voulez que je vous guide
   précisément.

> N'utilisez pas le câble USB d'un ordinateur et le WiFi en même temps : les deux se partagent la même liaison série.

## Écrire le programme (une seule fois, avec un câble)

Fichiers prêts à l'emploi : GitHub → **Releases** → `wifi-bridge-vN` (ou onglet *Actions* → *Firmware pont WiFi* → artefact
`ArcLibre-wifi-bridge`). Il faut un adaptateur USB-série **3,3 V** (CP2102, CH340 en 3,3 V, FT232…).

| Adaptateur | ESP32 |
|---|---|
| GND | GND |
| 3V3 (ou 5V sur l'entrée 5 V de la carte) | alimentation |
| TX | RX0 (GPIO3) |
| RX | TX0 (GPIO1) |

Mettez `IO0` à la masse **pendant la mise sous tension** (ou pendant une impulsion sur `EN`), puis :

```bash
pip install esptool
esptool.py --chip esp32 --baud 460800 write_flash 0x0 arclibre-wifi-bridge-complet.bin
```

(Autre possibilité : <https://espressif.github.io/esptool-js/> dans Chrome sur ordinateur, adresse `0x0`.)
Retirez ensuite le pont `IO0` et redémarrez.

Les mises à jour suivantes se font **sans câble** : page de la carte → *Mettre à jour le programme* →
`arclibre-wifi-bridge-mise-a-jour.bin`.

## Utilisation

1. Alimentez la machine. Sur le téléphone, rejoignez le WiFi `ArcLibre-XXXX`.
   Android indique « pas d'accès à Internet » : choisissez de **rester connecté** et gardez les **données mobiles activées**.
2. Ouvrez la page <http://192.168.4.1/> dans un navigateur. Si « GRBL » affiche *répond*, tout est bon. Sinon, touchez
   **Détecter** (la machine doit être allumée) : le pont essaie les paires de broches usuelles et garde celle où GRBL répond.
   Sinon saisissez RX/TX à la main.
3. Dans ArcLibre → onglet **Machine** → **WiFi**, adresse `192.168.4.1` → **Connecter la machine**.

### Garder Internet pendant la découpe

- **Réseau de la carte (`ArcLibre-XXXX`)** : l'appli Android lie sa connexion à la carte au WiFi uniquement ; le reste
  (mises à jour…) reste sur les données mobiles.
- **WiFi de la maison** : réglez le nom et le mot de passe de votre WiFi sur la page de la carte. La carte l'affiche
  ensuite avec son adresse (par ex. `192.168.1.42`) ; saisissez-la dans ArcLibre. Le téléphone garde alors Internet normalement.
- **Partage de connexion du téléphone** : la carte peut le rejoindre. Les téléphones n'étant alors pas clients WiFi,
  ArcLibre se connecte normalement à l'adresse que la carte affiche (visible dans la liste des appareils connectés du téléphone).

## Réglages sur la page de la carte

- Mot de passe du réseau `ArcLibre-XXXX` : changez-le (8 caractères minimum). Toute personne qui rejoint ce réseau peut piloter la machine.
- WiFi à rejoindre : facultatif.
- Broches RX/TX, vitesse (115200 pour la plupart des cartes GRBL).
- Réinitialisation : lien *effacer les réglages* en bas de page.

## Compiler soi-même

```bash
pip install platformio
cd firmware/wifi-bridge
pio run            # produit .pio/build/esp32/firmware.bin
pio run -t upload  # écriture directe par câble
```

Le dossier `src/main.cpp` contient tout le programme (environ 450 lignes).

## Dépannage

| Symptôme | Piste |
|---|---|
| Le WiFi `ArcLibre-…` n'apparaît pas | Programme non écrit, ou `IO0` encore à la masse ; vérifiez l'alimentation 3,3 V. |
| La page 192.168.4.1 s'ouvre mais GRBL « aucune réponse » | Câblage série : touchez Détecter ; vérifiez la masse commune, le niveau 3,3 V sur RX, et que TX/RX ne sont pas inversés. |
| ArcLibre : « Impossible de joindre la carte » | Le téléphone doit être sur le WiFi de la carte (ou celui de la maison) ; essayez l'adresse affichée sur la page de la carte. |
| Découpe interrompue net | Arrêt de sécurité : le WiFi a décroché. Rapprochez le téléphone, ou utilisez le WiFi de la maison. |
