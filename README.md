# Klereo Local

Pilotez votre piscine **Klereo Kompact M9** depuis **Home Assistant**, en local, avec une petite carte radio ESP32.

- Mesures, éclairage, filtration, chauffage, auxiliaires, plannings, alertes
- Aucun plugin à installer, aucun fichier à modifier
- L'application Klereo continue de fonctionner en parallèle
- Avec une carte USB OTG, sans clé USB à brancher :
  - sauvegarde du coffret (🚧 à tester)
  - mise à jour du firmware du coffret et de l'afficheur (🔒 prévue, bloquée pour l'instant)

👉 **[Installer](docs/INSTALLATION.md)** · **[Utiliser](docs/UTILISATION.md)** · [Page de flash](https://kouakattak.github.io/ha-klereo-local/)

> [!WARNING]
> **Version bêta.** Le protocole est vérifié sur un vrai coffret, comme la réception et les commandes avec les cartes XIAO ESP32-S3 et WiFi LoRa 32 V4. Le DevKit V1 reste à tester.
> Projet indépendant, **non affilié à Klereo**, à utiliser à vos risques.
> Le boîtier **Klereo Connect** doit rester branché.

## Pourquoi ce projet

Klereo vend le boîtier **Klereo Connect**, qui permet de suivre et de piloter sa piscine à distance. Mais avec un compte client, la plupart des réglages sont bloqués sur le site : Klereo les réserve aux comptes « avancés » et aux professionnels. Pourtant, le propriétaire y a accès sur l'afficheur de sa piscine. Quelques exemples :

| Réglage | Site Klereo (compte client) | Afficheur de la piscine |
|---|---|---|
| Consignes pH, Redox et chlore | ❌ | ✅ |
| Lancement d'un chlore choc | ❌ | ✅ |
| Étalonnage des sondes | ❌ | ✅ |

Nous avons demandé plusieurs fois à Klereo d'ouvrir ces réglages aux clients, sans succès. **Nous avons donc acheté un système que nous ne pouvons pas contrôler entièrement à distance.**

Autre inconvénient : tout passe par les serveurs de Klereo, et les informations mettent parfois plus de 10 minutes à s'actualiser.

Ce projet donne accès à ces réglages **depuis Home Assistant, sans passer par Internet**. La passerelle communique par radio avec le coffret, comme le boîtier Connect. Les mesures sont à jour en une minute en moyenne, deux au maximum.

La sécurité reste une priorité : à l'installation, la passerelle est en lecture seule. C'est vous qui choisissez ensuite ce qu'elle a le droit de modifier, et les valeurs hors limites sont refusées.

## Matériel nécessaire

- Un coffret **Klereo Kompact M9** et son boîtier **Klereo Connect**
- **Home Assistant**
- Une carte radio, au choix :

  | Carte | Montage | USB OTG |
  |---|---|---|
  | **Seeed XIAO ESP32-S3 + Wio-SX1262** (`102010611`) | **Recommandée** : rien à souder, antenne fournie | ✅ |
  | WiFi LoRa 32 V4 (863-870 MHz) | Carte tout-en-un, avec écran | ✅ |
  | ESP32 DevKit V1 + module SX1262 868 MHz | À câbler soi-même | ❌ |

  L'**USB OTG** permet à la carte de se faire passer pour une clé USB, afin de sauvegarder le coffret et, plus tard, de mettre à jour son firmware. Le reste fonctionne sans.
- Une **antenne 868 MHz**, si elle n'est pas fournie avec la carte
- Un câble **USB de données** et un chargeur 5 V / 1 A

Détails et branchements dans le [guide d'installation](docs/INSTALLATION.md).

## Avancement

| Fonction | État |
|---|---|
| Lecture et commandes du M9 | ✅ Lecture et commandes vérifiées depuis les cartes XIAO et V4 |
| Carte XIAO ESP32-S3 + Wio-SX1262 | ✅ Réception et commandes, 🚧 USB à tester ([#7](https://github.com/kouakattak/ha-klereo-local/issues/7)) |
| Carte ESP32 DevKit V1 | 🚧 Radio à tester ([#5](https://github.com/kouakattak/ha-klereo-local/issues/5), [#7](https://github.com/kouakattak/ha-klereo-local/issues/7)) |
| Carte WiFi LoRa 32 V4 | ✅ Réception et commandes, 🚧 USB à tester ([#7](https://github.com/kouakattak/ha-klereo-local/issues/7)) |
| Tableau de bord Home Assistant | ✅ [Prêt à copier](homeassistant/README.md) ([#4](https://github.com/kouakattak/ha-klereo-local/issues/4), [#6](https://github.com/kouakattak/ha-klereo-local/issues/6)) |
| Sauvegarde du M9 sur clé USB virtuelle | 🚧 À tester ([#3](https://github.com/kouakattak/ha-klereo-local/issues/3)) |
| Mise à jour du firmware Klereo par USB | 🔒 Bloquée, jamais testée : seules les versions sont affichées |
| Fonctionnement sans boîtier Connect | 🔒 Bloqué, jamais testé ([#2](https://github.com/kouakattak/ha-klereo-local/issues/2)) |

## Pour les développeurs

- [Architecture](docs/ESPHOME_HA_ARCHI.md) : matériel, radio, composant ESPHome, droits d'accès
- [Protocole K-Link](docs/REVERSE_ENGINEERING.md) : trames, commandes, registres
- `tools/` : scripts de capture et d'émission pour HackRF One (non nécessaires pour Home Assistant)

## Licence

[GPL-3.0](LICENSE) : libre à utiliser et à modifier ; les versions redistribuées doivent rester libres.
