# Architecture

Document pour les développeurs. Pour installer la passerelle, voir le [guide d'installation](INSTALLATION.md). Pour les trames radio, voir le [protocole K-Link](REVERSE_ENGINEERING.md).

```mermaid
flowchart LR
    M9["Coffret Klereo M9"] <-->|"K-Link 868 MHz"| SX["SX1262"]
    SX <-->|SPI| ESP["ESP32<br/>composant klereo_local"]
    ESP <-->|"API ESPHome (Wi-Fi)"| HA["Home Assistant"]
    CONN["Klereo Connect"] <-->|"K-Link 868 MHz"| M9
```

## Modes de fonctionnement

| | Coexistence | Autonome |
|---|---|---|
| Boîtier Connect | Branché | Débranché ou absent |
| Lecture | Écoute des échanges M9 ↔ Connect (cycle d'environ 110 s) | La passerelle interroge le M9 (cycle de 2 à 3 min) |
| Commandes | Émises avec l'ID radio du Connect | Idem, ou ID à appairer |
| État | Seul mode disponible. Vérifié sur un vrai coffret avec la WiFi LoRa 32 V4 | **Verrouillé** (YAML, NVS et HA), jamais testé |

Inconnues du mode autonome : le M9 filtre-t-il l'adresse source ? Supporte-t-il l'absence du message périodique `0x56` ? Comment appairer un nouveau module ? Voir le [protocole, partie 6](REVERSE_ENGINEERING.md#6-commandes--éléments-restant-à-capturer--valider-optionnel).

## Identifiants radio

Chaque appareil Klereo a un identifiant unique de 24 bits. La passerelle démarre en découverte (aucune émission), retient le M9 au signal le plus fort et refuse de choisir si deux M9 sont à moins de 6 dB. **Appliquer IDs RF Découverts** enregistre les deux adresses en NVS. Le matériel présent est ensuite relevé pendant environ 2 minutes, avant un redémarrage.

Ne publiez jamais vos identifiants. Ceux de ce dépôt (`AABBCC`, `112233`…) sont fictifs. En YAML manuel, placez-les dans `secrets.yaml`.

## Matériel

### Brochage

| Signal SX1262 | XIAO ESP32-S3 + Wio-SX1262 | ESP32 DevKit V1 |
|---|---|---|
| SCK / MISO / MOSI | 7 / 8 / 9 | 18 / 19 / 23 |
| CS | 41 | 5 |
| DIO1 | 39 | 4 |
| BUSY | 40 | 16 |
| RESET | 42 | 17 |
| Commutateur d'antenne | 38 (+ `DIO2`) | `DIO2` |
| TCXO | `DIO3`, 1,8 V | `DIO3`, 1,8 V |
| Clé USB virtuelle | Oui | Non |

La WiFi LoRa 32 V4 a son propre firmware : [`klereo-local-bridge-heltec-v4.yaml`](../esphome/klereo-local-bridge-heltec-v4.yaml). Son amplificateur est déjà pris en compte : n'augmentez pas `tx_power_dbm`. Son préamplificateur de réception est contourné : près d'un vrai coffret, il faisait passer le bruit de -103 à -77 dBm. Son écran affiche pH, Redox, températures, filtration et alertes, une page toutes les 5 s ; l'image n'est envoyée que lorsque la radio est au repos.

### Options matérielles

Pour un autre module SX1262, dans le bloc `klereo_local:` d'un YAML compilé soi-même :

| Option | Défaut | Usage |
|---|---|---|
| `dio2_rf_switch` | `true` | `false` si `DIO2` ne pilote pas le commutateur d'antenne |
| `txen_pin` / `rxen_pin` | — | Broches `TXEN` / `RXEN` séparées (ex. Ebyte E22) |
| `regulator` | `dcdc` | `ldo` si le module n'a pas d'inductance DC-DC |
| `tcxo_voltage` | `1.8V` | Tension du TCXO alimenté par `DIO3` |
| `rf_switch_pin`, `reset_pin` | — | À omettre si absents |

Exemple complet : [`klereo-local-bridge.example.yaml`](../esphome/klereo-local-bridge.example.yaml) et [`secrets.example.yaml`](../esphome/secrets.example.yaml). Sans `access_level`, un YAML manuel démarre en `client` ; les firmwares prêts à l'emploi démarrent en `Readonly (0)`.

## Radio

| Paramètre | Valeur | Réglage SX1262 |
|---|---|---|
| Fréquence | 868,249 MHz | `SetRfFrequency(0x3643FBE7)` |
| Débit | 15 625 sym/s | `br = 0x010000` (exact) |
| Modulation | 2-FSK, sans filtre | `PulseShape = 0x00` |
| Déviation | ±19,6 kHz | `fdev = 0x005048` |
| Bande de réception | 117 kHz | `RxBandwidth = 0x0B` |
| Sync word | `55 57 55 99` (32 bits) | Fin du préambule + `111` + `F5` en Manchester |
| Paquet | Longueur fixe, sans CRC ni whitening | Manchester fait par logiciel |
| Calibration image | 863–870 MHz | `CalibrateImage(0xD7, 0xDB)` |
| Puissance | 14 dBm max | `SetPaConfig(0x04, 0x07, 0x00, 0x01)` + `SetTxParams(14, 0x04)` |
| Retour TX → RX | 100–150 µs en théorie | `SetRxTxFallbackMode(0x40)`, puis `SetRx(0)` dès `TxDone` |

**Réception**
- Le premier octet reçu après le sync word est `src[0]`, déjà aligné.
- Après une commande, la longueur attendue est connue : 36 octets bruts pour `84`, 80 pour `96`/`89`, 164 pour `AE`.
- En écoute, le buffer (240 octets) est lu sur `RxDone` ou 135 ms après le sync word. Il contient en général la question et la réponse. Il est aussi relu pendant la réception : dès qu'une réponse est complète, l'écoute est relancée. Sans cela, la valeur des sondes serait coupée, car le Connect enchaîne deux questions (`06` puis `05`) en 70 ms. `DIO1` réveille la boucle principale dès l'arrivée d'une trame. Mesuré sur une V4 placée loin du coffret : 97 % des réponses reçues.
- Le M9 répond environ 0,26 ms après la fin des données. Le détecteur de préambule est coupé pendant cette attente, ce qui laisse environ 0,8 ms de marge (mesurée au RTL-SDR, à confirmer avec le vrai module).

**Émission**
- Préambule `AA` × 4 et sync word générés par la puce, puis `Manchester(hdr[1..11] + corps + 01)` et `F8`.
- Le canal doit être calme depuis 50 ms. Seuil : bruit médian + 10 dB, entre -95 et -60 dBm. Les pointes isolées sont ignorées (3 mesures de suite nécessaires).
- L'état d'une sortie est relu 3 s après une commande.
- 3 essais au plus, espacés de 300 ms. Une commande non émise après 15 s est abandonnée.
- Une réponse n'est acceptée que si elle nous est adressée et porte le même compteur `cnt`.
- Limite légale de 1 % (36 s d'émission par heure) comptée dans le hub. L'interrogation autonome est plafonnée à 27 s.

## Logiciel

```text
esphome/
├── klereo-bridge.yaml, klereo-m9.yaml   # Entités des deux appareils HA
├── klereo-usb-storage.yaml              # Clé USB virtuelle (ESP32-S3)
├── klereo-local-bridge-*.yaml           # Firmwares XIAO (factory), DevKit V1 et V4
└── components/klereo_local/
    ├── sx1262_fsk.*                     # Pilote radio (ESP-IDF, sans RadioLib)
    ├── klink_codec.*                    # Manchester, sommes de contrôle, décodage
    ├── klereo_local.*                   # Hub : réception, découverte, NVS, filtrage
    ├── klereo_commands.cpp              # File d'émission, droits, bornes de sécurité
    ├── klereo_entities.cpp              # États et contrôles HA
    ├── klereo_fw_checker.*              # Versions publiées par Klereo
    ├── usb_virtual_key.*                # Clé USB (TinyUSB)
    └── *.py                             # Schéma YAML et entités
```

### Comportement

- **Entités** : le matériel absent et les contrôles hors niveau sont masqués au démarrage. Une sortie compte comme présente si elle a un relais (`map` ≠ `31`) ; la sortie `3` aussi dès qu'un électrolyseur est détecté. Un changement de niveau redémarre la passerelle. Remonter de niveau rend les mêmes `entity_id`.
- **Commandes** : file de 16, traitée avant les lectures automatiques. L'état affiché ne change qu'après la réponse du M9. Un refus ou un échec remet l'état réel et écrit la raison dans **Statut Dernière Action**.
- **Lien perdu** : après 180 s sans trame, les mesures passent à *inconnu*.
- **Alertes** : les 16 cases du M9 sont suivies et conservées en NVS, pour ne pas répéter un événement au redémarrage.
- **Versions des modules** : lues 30 s après le lien (`73` → `B4`), puis chaque jour. À partir de `Client (10)`.
- **Versions Klereo** : la version installée vient de la trame `AD`. Tant qu'elle est inconnue, les deux entités restent masquées.
- **Interface web locale** : sans mot de passe, donc coupée par défaut.

### Sécurités

1. Le niveau d'accès est vérifié dans l'ESP32 avant toute émission.
2. Les bornes portent sur les octets réellement écrits : pH 6,5–8,0, Redox 500–850 mV, chlore 0,2–5 ppm, eau 10–35 °C, pression, hors-gel, limites journalières, types de régulation. Seul `B.E. (40)` les lève. Les valeurs non numériques sont toujours refusées.
3. `VF1..4 (%)` n'est modifiable que pour une pompe à bus KlereoFlô (`pump_type == 1`).
4. Une écriture identique à la valeur connue est ignorée, pour ménager l'EEPROM du M9.

## Niveaux d'accès

Échelle reprise de l'afficheur Klereo, plus le niveau `0`. **Chaque niveau inclut les précédents.** Le tableau décrit les droits de l'afficheur ; toutes ces fonctions n'ont pas d'entité dans Home Assistant (voir [`klereo-m9.yaml`](../esphome/klereo-m9.yaml)).

| Niveau | Ce qu'il ajoute |
|---|---|
| `0` Readonly | Mesures, états, alertes, découverte. Aucune émission |
| `10` Client | Mode bassin, éclairage, filtration, chauffage, auxiliaires, plannings, interdictions, écrémage, consigne eau, max filtration, hors-gel, PAC, compteurs d'eau, suspension, calibration 1 point, horloge, afficheur |
| `16` Avancé | Consignes pH, Redox et chlore, seuil filtre, surveillance nuit, détails des consommations. Côté HA : sauvegarde USB |
| `18` Piscinier | **Sorties de dosage** (`2`, `3`, `8`, `15`), limites d'injection, volume, débit, type de pompe et nombre de vitesses, sondes de base, détections, priorités et sécurités, type de chauffage, appairage |
| `20` Expert | Vitesses de pompe (%) et par fonction, courbe de filtration, types de désinfectant et de correcteur pH, production électrolyseur, choc, délais de validation, interdictions liées à la couverture, capteurs avancés |
| `30` S.A.V. | Affectation des relais, contacteur et délais de pompe, vitesses Protection et Mesure, choix des sondes, dosage usine, pression de sécurité, tests, RAZ |
| `40` B.E. | Régulation adaptative, oxygène actif n° 2, options usine, debug, écritures brutes sans bornes |

> [!CAUTION]
> À partir de `18`, une erreur peut provoquer un **surdosage chimique** ou couper une sécurité. À partir de `20`, elle peut abîmer la pompe. À partir de `30`, elle peut inverser des relais ou faire chauffer sans débit. Notez vos réglages avant, et redescendez à `10` ou `16` ensuite.

## Actions Home Assistant

Les usages courants passent par les entités. Ces 9 actions (`esphome.<nom>_<action>`) couvrent le reste :

| Action | Trame | Niveau | Paramètres |
|---|---|:---:|---|
| `set_schedule` | `0D` | 10 (18 : dosage) | `plan_index` (`0..18`, `254` par vitesse, `255` calculé), `slots` (`08:00-12:00,14:00-18:00`, `:2` après une plage = vitesse, `Aucune` = vide) |
| `set_output_schedule` | `0D` | 10 | `schedule` (`0` éclairage, `1` filtration, `2..5` auxiliaires 1 à 4, `6` interdiction filtration, `7` interdiction chauffage, `8` écrémage), `slots` (même format). Utilisée par la carte Planning Klereo |
| `set_output` | `21` | 10 (18 : dosage et choc) | `out_index`, `mode` (`0..6, 8, 9`), `state` (`0..4`) |
| `calibrate_probe` | `74 05` | 10 | `probe_index`, `ref_value` (`0.0` = remise à zéro) ¹ |
| `enable_probe` | `74 04` | 18 | `probe_index`, `enabled` ¹ |
| `set_vf_function_speed` | `5D` | 20 (30 : Protection, Mesure) | `function_index` (`0..31`), `speed` (`0..4`) |
| `set_probe_thresholds` | `74 06` | 30 | `probe_index`, `min_val`, `max_val` ¹ |
| `write_param_raw` | `14` | Selon le champ | `offset` (`0..255`), `hex_bytes` (1 à 32 octets) |
| `write_extra_param_raw` | `5D` | Selon le champ | `offset` (`0..255`), `hex_bytes` (1 à 32 octets) |

¹ Format lu dans le firmware du M9, jamais émis en réel.

La réponse contient `ok`, `status` et `error_message`. `ok: true` veut dire « mise en file » : le résultat final arrive dans **Statut Dernière Action**.

### Plannings

- Format : `08:00-12:00,14:00-18:15`, par pas de 15 min. Une plage peut passer minuit. `Aucune` ou `off` efface tout. L'action accepte aussi 12 ou 36 octets en hexadécimal.
- Pompe à plusieurs vitesses (plan `254`) : `10:00-18:15:1`.
- Les numéros de plan ne sont pas ceux des sorties : `2` hybride, `3` désinfectant, `4` floculant, `8` Aux 4, `16` interdiction chauffage, `17` interdiction filtration, `18` écrémage.
- Le site Connect ne propose les interdictions et l'écrémage que pour une sortie en mode régulé (ou auto pour le chauffage).

## Clé USB virtuelle

Réservée à l'ESP32-S3 avec 8 Mo, branché sur le port USB du coffret. **Jamais testée sur un vrai M9.**

- Partition FAT32 de 4,375 Mio (`usb_msc`) et deux emplacements OTA de 1,75 Mio, en place dès le premier flash. Une sauvegarde complète pèse 4 Mio (`M9F_xxxx.KLR`) plus quelques Ko (`M9P_SAVE.KLR`).
- Au démarrage, le port USB-C reste libre pour un PC. La clé n'apparaît qu'avec **Monter Clé USB sur M9** (niveau `10`).
- **Sauvegarde** (niveau `16`) : `3A 00` confirme que le M9 voit la clé, puis `31 01 00` lance l'écriture.
- Après démontage, les fichiers sont listés dans **Clé USB Virtuelle**. Leur téléchargement reste à faire.
- Si le M9 coupe le 5 V en redémarrant, un drapeau NVS (`usb_persist_boot`) remonte la clé avant le Wi-Fi.
- Toute fonction USB est refusée si la carte n'est pas un ESP32-S3, ou si le M9 n'a pas confirmé la clé.

**Mise à jour du M9 par la clé** : bouton `Installer` bloqué volontairement. Le bootloader du M9 n'est pas dans les fichiers publics et son comportement est inconnu. Déroulé prévu : sauvegarde, dépôt du `.KLR`, montage, `34` (redémarrage), vérification de la version dans `AD`.

**Avant d'alimenter la carte par le port USB du M9**, vérifiez :
1. qu'il fournit 5 V en continu et supporte 350 à 450 mA, sans perturber les mesures pH et Redox ;
2. s'il coupe le 5 V au redémarrage. Si oui, prévoyez une alimentation séparée et ne reliez que `D+`, `D-` et `GND` ;
3. l'isolation (230 V à proximité), la chaleur et la portée Wi-Fi dans le coffret.

## Tests restant à faire sur le matériel

1. **Réception** : démarrage du SX1262, découverte, cycle complet sans erreur.
2. **Émission** : une lecture (`1E 00` → `96`), puis éclairage, consigne Redox et luminosité de l'afficheur, avec retour à l'état initial.
3. **Clé USB**, dans cet ordre : courant et détection, sauvegarde, puis comportement au redémarrage.
4. **Mode autonome** : lecture avec un `src` non appairé, puis Connect débranché pendant plusieurs heures, puis appairage si nécessaire. Le verrou (`set_standalone_allowed` / `validate_mode`) est à lever avant.
