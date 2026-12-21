# Installation

Comptez environ 10 minutes. Il faut un coffret **Klereo M9**, son boîtier **Connect** branché, et **Home Assistant**.

## 1. Choisir la carte

| Carte | Pour qui |
|---|---|
| **Seeed XIAO ESP32-S3 + Wio-SX1262** (`102010611`) | **Recommandée** : rien à souder, antenne fournie. Vérifiée sur un vrai coffret |
| ESP32 DevKit V1 + module SX1262 868 MHz | Si vous savez câbler ([branchements](#câblage-du-devkit-v1)) |
| WiFi LoRa 32 V4 (863-870 MHz) | Tout-en-un avec écran. Vérifiée sur un vrai coffret |

Prévoyez aussi un câble **USB de données** et un chargeur 5 V / 1 A.

## 2. Installer le programme

> [!CAUTION]
> Vissez ou clipsez l'**antenne avant de brancher** la carte. Sans antenne, la radio peut être endommagée.

1. Branchez la carte en USB sur un ordinateur.
2. Ouvrez **https://kouakattak.github.io/ha-klereo-local/** avec **Chrome** ou **Edge**.
3. Choisissez **votre carte** dans la liste, puis cliquez sur **Installer**.
4. Entrez votre Wi-Fi (**2,4 GHz** uniquement).
5. Installez la carte près du coffret de la piscine.

## 3. Ajouter à Home Assistant

1. Ouvrez *Paramètres → Appareils et services*.
2. Sur la carte **ESPHome — Klereo Local Bridge**, cliquez sur **Configurer**.

## 4. Trouver votre coffret

1. Ouvrez l'appareil **Klereo Local Bridge**.
2. Attendez 1 à 2 minutes que **Découverte RF M9** affiche votre coffret.
3. Cliquez sur **Appliquer IDs RF Découverts**.

Après environ 2 minutes, la carte redémarre. L'appareil **Klereo Kompact M9** n'affiche alors que vos équipements.

## 5. Autoriser les commandes

Au départ, la passerelle ne fait que **lire**. Pour piloter, changez **Niveau d'Accès RBAC** :

| Niveau | Ce qu'il permet |
|---|---|
| `Readonly (0)` | Lecture seule |
| **`Client (10)`** | Éclairage, filtration, chauffage, auxiliaires, plannings |
| `Avancé (16)` | + consignes pH, Redox et chlore |
| `Piscinier (18)` et plus | ⚠️ Dosage des produits et réglages du coffret : **risque de surdosage** |

La carte redémarre à chaque changement. **C'est terminé !** Suite : [utiliser la passerelle](UTILISATION.md).

## En cas de problème

| Problème | Solution |
|---|---|
| La carte n'apparaît pas sur l'ordinateur | Essayez un autre câble USB (de données). XIAO : maintenez `BOOT`, appuyez sur `RESET`, relâchez. DevKit : maintenez `BOOT` pendant l'installation |
| Introuvable dans Home Assistant | Vérifiez le Wi-Fi 2,4 GHz, ou ajoutez l'intégration ESPHome avec l'adresse IP de la carte |
| Aucun coffret découvert | Vérifiez l'antenne et le boîtier Connect, puis rapprochez la carte du coffret |
| « Plusieurs M9 au signal proche » | Une autre piscine Klereo est à portée : rapprochez la carte de votre coffret et réessayez |
| « Erreur : radio SX1262… » | Vérifiez l'emboîtement ou le câblage du module radio, puis redémarrez |
| Mesures « inconnu » | Plus rien reçu depuis 3 minutes : vérifiez le coffret, le Connect et la distance |
| Une commande ne marche pas | Lisez **Statut Dernière Action** : la raison y est écrite |

Pour une bonne liaison, **Signal Radio M9** doit être au-dessus de -90 dBm (-70 est mieux que -90).

## Câblage du DevKit V1

Exemple avec la **Waveshare Pico-LoRa-SX1262-868M**, cavalier `ANT_SW` sur `A` :

| ESP32 | Signal | Broche du module |
|---|---|---|
| 3V3 | Alimentation | `3V3` (36), **jamais le 5 V** |
| GND | Masse | `GND` |
| 18 | SCK | `GP10` |
| 23 | MOSI | `GP11` |
| 19 | MISO | `GP12` |
| 5 | CS | `GP3` |
| 4 | DIO1 | `GP20` |
| 16 | BUSY | `GP2` |
| 17 | RESET | `GP15` |

Les autres modules doivent avoir un TCXO 1,8 V. Sinon, voir les [options matérielles](ESPHOME_HA_ARCHI.md#options-matérielles).
