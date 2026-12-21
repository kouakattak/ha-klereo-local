# Utilisation

Un tableau de bord prêt à copier est disponible : [Ressources Home Assistant](../homeassistant/README.md).

Les éléments affichés dépendent de votre coffret et de votre niveau d'accès. Après l'ajout d'un équipement, cliquez sur **Actualiser Matériel M9**.

## Choisir le mode de la filtration

| Mode Filtration | Ce qui se passe |
|---|---|
| **Régulé** | Le M9 choisit les horaires selon la température de l'eau. Ils s'affichent dans **Planning Filtration Régulée** |
| **Plages horaires** | La pompe suit **vos** horaires, affichés dans **Plages Filtration** |
| **Vitesse 1 à 4** | La pompe tourne en continu |
| **Arrêt** | La pompe reste arrêtée : l'eau n'est plus traitée |
| Contre-lavage | Fait tourner la pompe pendant la durée réglée sur l'afficheur, pour un lavage manuel (jamais testé) |

Suivi de la pompe :

- **Vitesse Filtration** (pompe à vitesse variable) : `Arrêt` ou la vitesse en cours, `Vitesse 1` à `Vitesse 4`.
- **Puissance Pompe** (W) et **Énergie Pompe Jour** (kWh, remise à zéro à minuit) : l'énergie est calculée par la passerelle à partir de la puissance ; elle peut alimenter le tableau de bord Énergie de Home Assistant. Une pompe commandée par simple relais ne transmet aucune mesure : puissance et régime restent inconnus, et l'énergie à 0.

## Modifier un planning

Les plannings s'affichent dans **Plages Éclairage**, **Plages Filtration**… (`Aucune` = vide). Pour les modifier, ajoutez la carte **Planning Klereo** ([installation](../homeassistant/README.md#carte-planning-klereo)). Elle reprend la grille du site Klereo : une case par quart d'heure.

- **Clic** sur une case : marche / arrêt. Pour la filtration à vitesses : vitesse 1, 2… puis arrêt.
- **Majuscule + clic**, ou **glisser** le doigt ou la souris : même valeur sur toute la plage.
- **Valider** envoie le planning ; la carte affiche « Enregistré dans le coffret » quand il est confirmé.

Comme sur le site Klereo, la carte suit le mode de la sortie :

- Les plages d'une sortie ne s'affichent qu'en mode **Plages horaires**.
- En filtration **Régulé**, la carte montre le planning calculé par le coffret (lecture seule), et les cartes **Interdiction filtration** et **Écrémage** apparaissent.
- **Interdiction chauffage** n'apparaît qu'en chauffage **Auto**.

À savoir :

- Les plages se répètent chaque jour.
- Dans une automatisation, utilisez l'action `set_output_schedule` ([actions Home Assistant](ESPHOME_HA_ARCHI.md#actions-home-assistant)).
- Les plannings sont enregistrés dans le coffret : ils marchent même si Home Assistant est arrêté.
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

## Électrolyseur

- **Température Mini Électrolyseur** : sous cette température d'eau, l'électrolyseur s'arrête (réglage « Sécurité température » du coffret, 10 à 25 °C). En mode hybride, le chlore liquide prend alors le relais.
- **Mode Hybride** (lecture seule) : la pompe de chlore liquide suit le mode **Mode Régulation Désinfectant** ; comme dans l'application Klereo, on ne la règle pas à part.
- **Hybride Actif** : la pompe de chlore liquide injecte.
- **Courant Cellule** : une cellule qui produit consomme plusieurs ampères ; sous 0,2 A, la valeur affichée est 0 (électrolyseur à l'arrêt).

## Chlore choc

> [!CAUTION]
> Il dose du désinfectant pendant 24 h. Jamais testé en réel depuis la passerelle.

1. Passez au niveau `Piscinier (18)`.
2. Dans **Mode Régulation Désinfectant** (électrolyseur ou chlore liquide), choisissez **Traitement Choc**.
3. Pour couper le correcteur de pH pendant ce temps, réglez **Suspension pH** sur `24`. Remettez `0` pour annuler.

Pour arrêter le choc avant la fin, choisissez **Régulé**.

## Suspendre le traitement

**Suspension pH** (pH seul) et **Suspension Régulation** (pH et désinfectant) : réglez un nombre d'heures (`0` à `48`), `0` pour reprendre. Ensuite, la valeur affichée est le **temps restant**, arrondi à l'heure supérieure.

Le coffret ne transmet pas ce minuteur : la passerelle le compte elle-même. Après un redémarrage de la passerelle, la valeur reste inconnue tant qu'une suspension est en cours (alerte « Régulation suspendue »), et passe à `0` sinon.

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
