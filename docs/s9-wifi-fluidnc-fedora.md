# SculpFun S9 (carte 32 bits « 20220817 ») : passer en WiFi avec FluidNC, depuis Fedora

Votre carte a un ESP32 qui exécute déjà GRBL, mais le firmware d'origine n'a pas de WiFi. **FluidNC** est un firmware GRBL
pour ESP32 avec WiFi intégré (point d'accès, telnet port 23, interface web). Ce tuto remplace le firmware d'origine **après
l'avoir sauvegardé** : on peut toujours revenir en arrière (dernière section).

Il repose sur le travail de djwmarcx : <https://github.com/djwmarcx/sculpfun-32bit-fluidnc> (licence MIT, testé par son
auteur sur la même carte). Je n'ai rien pu essayer sur votre matériel : suivez les contrôles « avant de continuer ».

## Pourquoi c'est la bonne carte

| Contrôle | Votre carte |
|---|---|
| Sérigraphie `De By LYz 20220817` | oui (photo) |
| Module `ESP32-WROOM-32UE`, prise d'antenne U.FL | oui (photo) |
| `$I` = `[VER:1.1h.20230903:]` et `[OPT:V,15,128]` | oui |
| `$$` : 80 pas/mm, courses 410 × 400 mm, 6000 mm/min | oui |

Si l'un de ces points diffère, **arrêtez-vous** : les numéros de broches de la configuration ne seraient plus sûrs.

## Avant de commencer : sécurité (plasma)

- **Débranchez la torche et l'alimentation du plasma**, ainsi que le connecteur `V+ V- PWM` pendant toute l'opération.
  Pendant l'écriture, les broches de l'ESP32 peuvent changer d'état : la sortie PWM (GPIO4) commande votre torche.
- Les premiers essais se font **sans torche**, en mesurant la sortie PWM au multimètre ou avec une petite LED.
- **Antenne** : le module n'a pas d'antenne intégrée. Sans une antenne 2,4 GHz sur la prise U.FL, la portée est très faible.
- **Arrêt d'urgence** à portée de main et téléphone proche pendant une découpe : FluidNC, comme le firmware d'origine, ne coupe pas la torche si le
  WiFi tombe (GRBL termine les mouvements déjà reçus).
- **Changez le mot de passe du WiFi** (le mot de passe d'origine, `12345678`, est public) : il n'y a pas de connexion à demander
  sur le telnet, l'interface web ni WebDAV : quiconque est sur le réseau peut piloter la machine.

## 1. Préparer Fedora

```bash
sudo dnf install -y python3 python3-pip
python3 -m venv ~/esp-venv
source ~/esp-venv/bin/activate
pip install esptool pyserial
```

Droit d'utiliser les ports série (groupe `dialout`), puis **fermez et rouvrez votre session** :

```bash
sudo usermod -aG dialout $USER
```

ModemManager s'empare parfois des adaptateurs CH340 et perturbe l'écriture. Arrêtez-le le temps de l'opération :

```bash
sudo systemctl stop ModemManager
```

Branchez la carte en USB (câble de données, directement sur l'ordinateur, sans concentrateur) et vérifiez :

```bash
lsusb | grep 1a86
ls /dev/ttyUSB*
```

Vous devez voir `1a86:7523` (CH340) et `/dev/ttyUSB0`. Dans la suite, remplacez `/dev/ttyUSB0` si le port est différent.
À chaque nouveau terminal, refaites `source ~/esp-venv/bin/activate`.

## 2. Noter les réglages d'origine

```bash
python3 -m serial.tools.miniterm /dev/ttyUSB0 115200
```

Tapez `$I`, puis `$$`, puis `$#`, puis `$N`, et copiez les réponses dans un fichier texte. Sortie : `Ctrl+]`.

## 3. Sauvegarder TOUT le firmware d'origine (indispensable)

```bash
esptool --chip esp32 -p /dev/ttyUSB0 flash-id
```

Notez la taille détectée (attendue : `8MB`). Puis :

```bash
esptool --chip esp32 -p /dev/ttyUSB0 -b 230400 read-flash 0 ALL sculpfun-origine.bin
```

```bash
esptool --chip esp32 -p /dev/ttyUSB0 -b 230400 verify-flash 0 sculpfun-origine.bin
```

Le contrôle doit se terminer par `Verification successful (digest matched)`. Sinon, recommencez (baud plus bas : `-b 115200`).
Gardez ensuite deux copies du fichier (ordinateur + clé USB ou nuage) :

```bash
sha256sum sculpfun-origine.bin
```

Aucun bouton à presser : esptool met normalement la carte en mode écriture tout seul. Si la connexion échoue (`Failed to connect`),
changez de câble ou de port, et dites-moi le message exact avant d'aller plus loin.

## 4. Écrire FluidNC

Téléchargez la version **v4.1.1** (celle testée) sur <https://github.com/bdring/FluidNC/releases>, fichier `fluidnc-v4.1.1-posix.zip`
(la version « posix » est celle de Linux). Puis, dans un dossier vide :

```bash
unzip ~/Téléchargements/fluidnc-v4.1.1-posix.zip
cd fluidnc-v4.1.1-posix
```

Les trois scripts fournis, dans cet ordre (le premier est facultatif : il efface aussi les anciens réglages de la carte) :

```bash
sh erase.sh
```

```bash
sh install-wifi.sh
```

```bash
sh install-fs.sh
```

Si un script réclame le port série, consultez son aide (`sh install-wifi.sh -h`) : le port est `/dev/ttyUSB0`. À défaut, l'écriture manuelle
équivalente (adresses données par l'auteur ; adaptez les noms de fichiers à ce que contient le dossier) est :

```bash
esptool --chip esp32 -p /dev/ttyUSB0 -b 230400 write-flash 0x1000 bootloader.bin 0x8000 partitions.bin 0xe000 boot_app0.bin 0x10000 firmware.bin 0x3d0000 littlefs.bin
```

Débranchez puis rebranchez la carte : un réseau WiFi **`FluidNC`** apparaît (mot de passe `12345678`).

## 5. Installer la configuration de la carte

Téléchargez la configuration de l'auteur, **relisez-la** (broches : moteurs X = GPIO 27/26, Y = 33/32, enable = 25, PWM = 4) :

```bash
curl -LO https://raw.githubusercontent.com/djwmarcx/sculpfun-32bit-fluidnc/main/config.yaml
```

Rejoignez le WiFi `FluidNC`, ouvrez <http://192.168.0.1>, envoyez `config.yaml` dans le gestionnaire de fichiers, puis redémarrez
(`$Bye`, ou débranchez/rebranchez). Autre méthode en une ligne :

```bash
curl -T config.yaml http://192.168.0.1/flash/config.yaml
```

La configuration reprend vos réglages d'origine (80 pas/mm, courses 410 × 400 mm, PWM 2 kHz sur GPIO4, sortie torche à 0 % en alarme).
Les fins de course sont actifs à l'état haut ; si vous n'en avez pas branché, une alarme au démarrage se règle avec `$X`.

## 6. Mot de passe et réseau

Dans l'interface web (ou avec les commandes `$AP/Password=…`, vérifiables dans la liste `$S`), changez le mot de passe du réseau `FluidNC`.
Pour que le téléphone garde Internet, vous pouvez aussi faire rejoindre à la carte le WiFi de la maison (mode `STA>AP` :
elle rejoint votre box ; son propre réseau ne revient qu'en cas d'échec de la connexion, voir la section 9). Le WiFi est en **2,4 GHz** uniquement.

## 7. Connecter ArcLibre

1. Sur le téléphone, rejoignez le réseau `FluidNC` ; **gardez les données mobiles activées** et choisissez de rester connecté si Android prévient qu'il n'y a pas d'Internet.
2. ArcLibre (version 0.5.1 ou plus, avec l'APK à jour) → onglet **Machine** → **WiFi** → adresse **`192.168.0.1`** (et non 192.168.4.1) → **Connecter la machine**.
3. Essai **sans torche** : déplacements au pavé, « Voir l'encombrement », puis un petit fichier. Mesurez le signal sur la sortie PWM :
   `M3 S1000` doit donner 100 % pendant la découpe et 0 % à l'arrêt, au pierçage comme en déplacement. Vérifiez ce comportement
   (en particulier pendant la temporisation de pierçage) avant de rebrancher la torche.

## 8. Installer ArcLibre sur la carte (navigateur, iPhone, PWA impossible en WiFi)

L'appli installée depuis GitHub (PWA, en `https`) **ne peut pas** parler à la carte en WiFi : les navigateurs interdisent à une page `https`
d'ouvrir une connexion non chiffrée vers la carte. Deux solutions :

- **Android : l'APK** (release `android-vN` du dépôt), qui fait cette liaison lui-même : onglet Machine → WiFi → `192.168.0.1`.
  C'est la meilleure voie sur Android, car elle garde les données mobiles.
- **Tout navigateur (iPhone, ordinateur) : ArcLibre hébergé par la carte.** La carte sert ArcLibre à `http://192.168.0.1/` (en `http`, donc la
  liaison est permise). ArcLibre s'y connecte tout seul en WiFi.

La mémoire de fichiers de FluidNC ne fait que **192 Ko** : son interface web (109 Ko) et ArcLibre (97 Ko compressé) ne tiennent pas ensemble.
Le script `tools/arclibre-sur-fluidnc.sh` **remplace** l'interface de FluidNC par ArcLibre, après l'avoir sauvegardée, et sait la remettre.
Les réglages de la carte restent possibles par `config.yaml` (étape 5) ou par un terminal série.

Sur l'ordinateur, avec Internet (le dépôt cloné, ou le script téléchargé seul) :

```bash
sh tools/arclibre-sur-fluidnc.sh preparer
```

Puis rejoignez le WiFi de la carte, et :

```bash
sh tools/arclibre-sur-fluidnc.sh installer 192.168.0.1
```

Le script sauvegarde `config.yaml` et l'interface d'origine dans `./sauvegarde-carte`, supprime l'interface de FluidNC, envoie ArcLibre et vérifie les fichiers.
Ouvrez ensuite `http://192.168.0.1/` : onglet Machine → **Connecter**. Les polices et les icônes ne sont pas envoyées (pas de place) : l'affichage
utilise la police du système. Pour remettre l'interface d'origine de FluidNC :

```bash
sh tools/arclibre-sur-fluidnc.sh restaurer 192.168.0.1
```

Sur Android, avec les données mobiles activées, le navigateur peut tenter d'atteindre `192.168.0.1` par le réseau mobile et échouer : utilisez l'APK.

## 9. Faire rejoindre le WiFi de l'atelier à la carte (`plasmarc.local`)

Par défaut, la carte crée son propre WiFi (point d'accès). Vous pouvez lui faire rejoindre le WiFi de l'atelier (ou de la maison) pour l'utiliser depuis n'importe quel appareil du réseau, et lui donner un nom.

1. Connectez-vous au WiFi de la carte, ouvrez ArcLibre (page hébergée sur la carte, ou APK en WiFi), puis **Connecter la machine** (onglet Machine).
2. Ouvrez la carte **Réseau de la carte (WiFi FluidNC)**, en bas de l'onglet (visible seulement en liaison WiFi, hors découpe).
3. **Chercher les réseaux**, puis choisissez le vôtre (ou tapez son nom), saisissez le mot de passe (8 caractères au moins) et le **nom de la carte** (par défaut `plasmarc`, lettres, chiffres et tirets).
4. **Enregistrer et redémarrer**. La carte écrit `$Hostname`, `$Sta/SSID`, `$Sta/Password` et `$WiFi/Mode=STA>AP`, puis redémarre.
5. Rejoignez avec votre appareil le même WiFi, puis ouvrez `http://plasmarc.local`.

À savoir :

- Mode `STA>AP` : la carte essaie d'abord le WiFi de l'atelier (environ 40 s). Si elle y arrive, **son point d'accès disparaît** ; sinon (mauvais mot de passe, réseau éteint) il revient et vous pouvez recommencer. Vous ne perdez donc pas la carte.
- `.local` fonctionne en général sur Fedora, macOS, iPhone et Windows. **Il peut ne pas fonctionner sur Android** (navigateur ou APK) : utilisez alors l'adresse IP de la carte, lisible dans la liste des appareils de votre box, ou dans ArcLibre (bouton « Adresse actuelle de la carte »), et saisissez-la dans « Adresse de la carte » de l'APK.
- Conseil : réservez une adresse fixe à la carte dans votre box, pour que l'adresse ne change pas.
- Pour revenir au point d'accès seul : dans la console, `$WiFi/Mode=AP` puis `$System/Control=RESTART`.
- Non vérifié sur le matériel : le format exact de la liste des réseaux et la résolution `.local` du firmware. Si la liste reste vide, tapez le nom à la main.

## Revenir au firmware d'origine

À tout moment, avec le fichier de sauvegarde de l'étape 3 :

```bash
esptool --chip esp32 -p /dev/ttyUSB0 -b 230400 write-flash 0 sculpfun-origine.bin
```

La sauvegarde contient aussi la partition des réglages : tous vos `$` d'origine reviennent.

## En cas de problème

| Symptôme | Piste |
|---|---|
| `Permission denied: /dev/ttyUSB0` | Vous n'êtes pas encore dans le groupe `dialout` : fermez et rouvrez la session. |
| `Failed to connect` / port occupé | Câble de données, port USB direct, `sudo systemctl stop ModemManager`. |
| `Corrupt data, expected 0x1000 bytes` à la lecture | Baud plus bas (`-b 115200`), ou le script `tools/esp32-dump-chunked.sh` du dépôt de djwmarcx. |
| Rien après l'écriture | Débranchez/rebranchez ; `miniterm` à 115200 bauds puis `$I` doit répondre `FluidNC`. |
| WiFi très faible | Antenne 2,4 GHz sur la prise U.FL. |
| Axe X inversé | Dans `config.yaml`, section `x:`, `direction_pin: gpio.26:low` devient `direction_pin: gpio.26` (laisser `step_pin` tel quel). |
| Alarme à chaque démarrage | Entrées de fins de course non câblées : `$X`, ou voir `check_limits` dans `config.yaml`. |
| La torche ne s'allume pas pendant les pointages / le délai de perçage (GRBL 1.1, `$$` montre `$32=1`) | Mode laser actif : la sortie n'est active que pendant les coupes. Pour un plasma, `$32=0` (ArcLibre propose le réglage à la connexion). Avec `$32=0`, ArcLibre coupe la torche pendant une pause (commande temps réel `0x9E`) et la rallume à la reprise ; testez torche coupée. |
