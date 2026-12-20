# Tableau de bord Home Assistant

1. Ouvrez [dashboard_klereo.yaml](dashboard_klereo.yaml) et remplacez partout `XXXXXX` par les 6 derniers caractères du nom de votre passerelle (visibles dans ses entités, ex. `a1b2c3`).
2. Dans Home Assistant : *Paramètres → Tableaux de bord → Ajouter un tableau de bord*.
3. Ouvrez-le, puis **⋮ → Modifier → ⋮ → Éditeur de configuration brut**. Collez le texte et enregistrez.

Les cartes s'adaptent à votre **Niveau d'Accès RBAC**. Home Assistant 2024.6 ou plus récent est nécessaire.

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
