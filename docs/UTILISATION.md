# Utilisation

Un tableau de bord prêt à copier est disponible : [Ressources Home Assistant](../homeassistant/README.md).

Les éléments affichés dépendent de votre coffret et de votre niveau d'accès. Après l'ajout d'un équipement, cliquez sur **Actualiser Matériel M9**.

## Choisir le mode de la filtration

| Mode Filtration | Ce qui se passe |
|---|---|
| **Régulé** | Le M9 choisit les horaires selon la température de l'eau. Ils s'affichent dans **Planning Filtration Régulée** |
| **Plages horaires** | La pompe suit **vos** horaires, écrits dans **Plages Filtration** |
| **Vitesse 1 à 4** | La pompe tourne en continu |
| **Arrêt** | La pompe reste arrêtée : l'eau n'est plus traitée |
| Contre-lavage | Fait tourner la pompe pendant la durée réglée sur l'afficheur, pour un lavage manuel (jamais testé) |

## Écrire un planning

| Vous voulez | Écrivez |
|---|---|
| De 19 h à 22 h 15 | `19:00-22:15` |
| Deux créneaux | `08:00-12:00,14:00-18:00` |
| Toute la nuit | `22:00-06:00` |
| Filtration en vitesse 2 | `10:00-18:00:2` |
| Tout effacer | `Aucune` |

- Les horaires vont de 15 en 15 minutes et se répètent chaque jour.
- Ils sont enregistrés dans le coffret : ils marchent même si Home Assistant est arrêté.
- **Plages Éclairage**, **Filtration** et **Auxiliaire** ne s'appliquent que si le mode correspondant est sur **Plages horaires**.
- **Interdiction Filtration**, **Interdiction Chauffage** : heures où l'appareil ne doit pas tourner.
- **Planning Écrémage** : heures où la pompe passe en vitesse élevée.

Les interdictions et l'écrémage sont prévus pour le mode régulé.

## Éclairage et auxiliaires

- **Interrupteur** : allume ou éteint.
- **Mode « Minuterie »** : allume tout de suite, puis éteint après la durée réglée (2 à 240 minutes). Ensuite, l'interrupteur relance la minuterie à chaque allumage, jusqu'à ce que vous changiez de mode.
- **Mode « Synchro »** : suit la filtration.

## Écran et voyant (WiFi LoRa 32 V4)

L'écran fait défiler pH et Redox, températures, puis filtration, alertes et adresse IP. La LED blanche est allumée quand le coffret est reçu, éteinte sinon.

Les interrupteurs **Écran** et **Voyant LED** permettent de les éteindre. La LED orange indique la charge de la batterie : elle ne se règle pas.

## Chlore choc

> [!CAUTION]
> Il dose du désinfectant pendant 24 h. Jamais testé en réel depuis la passerelle.

1. Passez au niveau `Piscinier (18)`.
2. Dans **Mode Régulation Désinfectant**, choisissez **Traitement Choc**.
3. Pour couper le correcteur de pH pendant ce temps, réglez **Suspension pH** sur `24`. Remettez `0` pour annuler.

Pour arrêter le choc avant la fin, choisissez **Régulé**.

## Alertes

- **Liste des Alertes** : toutes les alertes en cours. Le M9 peut en signaler que l'application Klereo ne montre pas.
- **Alerte M9** : événement à utiliser dans vos automatisations. Types : `defaut_sonde`, `pile_faible`, `seuil_minimum`, `seuil_maximum`, `hors_gel`, `fuite_eau`, `filtration`, `suspension_regulation`, `max_injection_atteint`, `electrolyseur`, `pompe_a_chaleur`, `alerte_systeme`.

## Mises à jour

- **Firmware Passerelle** : se met à jour en un clic.
- **Firmware Klereo M9** et **Afficheur** : vous préviennent d'une nouvelle version, sans pouvoir l'installer. Coupez **Vérif. MAJ Klereo en ligne** pour ne rien vérifier sur Internet.

## Bon à savoir

- Les mesures se renouvellent toutes les 2 minutes environ, comme l'état du volet (`on` = ouvert).
- **Contact AB**, **Entrée GH**… : `on` = contact fermé ou tension présente. **Affectation** indique à quoi sert l'entrée.
- **Décalage Horloge M9** : écart avec Home Assistant, en secondes. **Synchroniser Horloge M9** le corrige.
- **Interface Web Locale** : désactivée au départ, car elle n'a pas de mot de passe.

## Sauvegarder le M9 (expérimental)

Uniquement avec une carte **ESP32-S3** branchée sur le port USB du coffret. Fonction jamais testée en réel.

1. Activez **Monter Clé USB sur M9**.
2. Attendez que **ESP Branché sur USB M9** soit connecté.
3. Cliquez sur **Sauvegarder M9 sur USB** (niveau `Avancé (16)`).

Les fichiers sont listés dans **Clé USB Virtuelle**. Ils ne peuvent pas encore être téléchargés.
