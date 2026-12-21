# Tableau de bord Home Assistant

Trois onglets :

- **Piscine** : mesures, alertes, filtration, éclairage, traitement, bandeaux pendant un chlore choc ou une suspension, courbes sur 7 jours (température, pH, Redox). Ce qu'on regarde tous les jours.
- **Plannings** : les grilles horaires (carte ci-dessous).
- **Réglages** : consignes pH et Redox, mode bassin, modes de régulation (pH, traitement avec chlore choc), suspensions, auxiliaires, état de la passerelle.

Installation :

1. Installez la [carte Planning Klereo](#carte-planning-klereo) (étape 1), sinon l'onglet Plannings reste vide.
2. Ouvrez [dashboard_klereo.yaml](dashboard_klereo.yaml) et remplacez partout `XXXXXX` par les 6 derniers caractères du nom de votre passerelle (visibles dans ses entités, ex. `a1b2c3`).
3. Dans Home Assistant : *Paramètres → Tableaux de bord → Ajouter un tableau de bord*.
4. Ouvrez-le, puis **⋮ → Modifier → ⋮ → Éditeur de configuration brut**. Collez le texte et enregistrez.

Une carte n'apparaît que si son entité existe : rien ne s'affiche pour le matériel absent, ni pour les commandes au-dessus de votre **Niveau d'Accès RBAC**. Home Assistant 2025.3 ou plus récent est nécessaire.

## Carte Planning Klereo

Grille des plages horaires, comme sur le site Klereo : une case par quart d'heure, clic pour allumer ou éteindre, Majuscule + clic ou glisser pour toute une plage, puis **Valider**.

1. *Paramètres → Tableaux de bord → ⋮ → Ressources → Ajouter une ressource*. URL : `https://kouakattak.github.io/ha-klereo-local/klereo-planning-card.js`, type **Module JavaScript**. Rechargez la page.
2. Dans un tableau de bord, ajoutez une carte **Manuel** :

```yaml
type: custom:klereo-planning-card
entity: sensor.klereo_kompact_m9_plages_filtration
```

Une carte par planning : `plages_eclairage`, `plages_filtration`, `plages_auxiliaire_1` à `4`, `interdiction_filtration`, `interdiction_chauffage`, `planning_ecremage`.

| Option | Rôle |
|---|---|
| `name` | Titre de la carte |
| `always` | `true` : afficher même quand le mode de la sortie n'utilise pas ce planning |
| `speeds` | Filtration : nombre de vitesses de la pompe (sinon jusqu'à 4) |
| `device` | Avec plusieurs passerelles, si la carte ne trouve pas la bonne : nom du nœud ESPHome, ex. `klereo_local_v4_a1b2c3` |

La carte suit le mode de la sortie, comme le site Klereo : elle ne s'affiche que lorsque le planning sert (voir [Utilisation](../docs/UTILISATION.md#modifier-un-planning)). Il faut le niveau d'accès **Client (10)** ou plus pour valider.
