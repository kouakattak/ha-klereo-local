# Protocole radio K-Link (Klereo Kompact M9)

Spécification obtenue par rétro-ingénierie, à des fins d'interopérabilité. Projet **non affilié à Klereo**.

- **Sources** : captures et émissions réelles (RTL-SDR, HackRF One) sur un Kompact Plus M9 (carte P119, firmware `2.10G`), et lecture des firmwares `MKPC213A` (coffret) et `MKAF213A` (afficheur). Contrôle automatique : `tools/verify_spec.py`.
- **« Vérifié »** = observé ou émis en réel. **« Confirmé firmware »** = lu dans le code, jamais émis.
- Les identifiants radio (`AA BB CC`, `11 22 33`, `DD EE FF`, `44 55 66`) sont **fictifs**.

> [!CAUTION]
> Les écritures sur les sorties de dosage (`2` pH, `3` désinfectant, `8` floculant, `15` hybride) présentent un risque sanitaire et matériel.

---

## 1. Couche Physique (RF) & Format Filaire (vérifié RX + TX)

### 1.1 Paramètres radio

| Paramètre | Valeur vérifiée |
|---|---|
| Modulation | **2-FSK** continue en phase |
| Fréquence centrale | Connect : **868,2513 MHz** / M9 : **868,2477 MHz** (±0,4 kHz ; décalage de quartz propre à chaque exemplaire). TX recommandé : **868,249–868,250 MHz** (en SDR : LO `868,000 MHz` + offset `+250 kHz` pour éviter la fuite DC) |
| Déviation | **±19,6 kHz** (mesuré 19,58 Connect / 19,60 M9, ±0,1 ; une émission SDR à ±20,5 kHz est aussi acceptée par le M9) |
| Débit symbole | Nominal **15 625 sym/s** (64 µs/symbole ; 7 812,5 bit/s utiles) ; mesuré M9 **15 625,2**, Connect **15 639,5** (+0,09 %, sans effet sur le décodage) |
| Codage | **Manchester** MSB first : bit `1` = `01` (bas→haut), bit `0` = `10` (haut→bas) |
| Turnaround M9 (`Q → R`) | **~0,26 ms** après la fin des données (0,20–0,33 ; 37 échanges), soit presque dès la fin du postambule : il n'y a quasiment pas de silence entre `Q` et `R` |
| Cadence polling Connect | ~1,066 s entre requêtes ; cycle complet ~110–120 s |

> Mesures du 18/12/2026 au HackRF One, horloge étalonnée sur trois porteuses LTE 800 MHz (erreur −0,2 à −0,9 ppm), chaîne de mesure validée sur signal synthétique. 91 trames décodées, 0 erreur de checksum.

### 1.2 Structure exacte sur l'air (identique pour `Q` et `R`)
```
[Préambule: 32..34 syms "10"] [Sync: "111"] [Manchester(En-tête 12B + Corps LB + 0x01)] [Postambule: "11111"]
```
- **En-tête (12 octets)** : `F5 | src(3) | 87 | dst(3) | L | flags(2) | ck_hdr`
  - `flags` : `00 43` (requête `Q`) / `00 00` (réponse `R`)
  - `ck_hdr` : `(0xFF - sum(hdr[0:11])) & 0xFF` (somme des 12 octets ≡ `0xFF` mod 256)
- **Corps (`L` octets)** : `kind | cnt | arglen | cmd | args(arglen) | ck_body`
  - `kind` : `5A` (requête `Q`) / `54` (réponse `R`)
  - `cnt` : compteur 8 bits (le M9 répond avec le même `cnt` ; **aucun filtrage strict de compteur en TX** — un compteur arbitraire est accepté même Connect branché)
  - `ck_body` : `(0xFF - sum(body[0:L-1])) & 0xFF`
- **Octet de fin obligatoire** : **`0x01`** (`10 10 10 10 10 10 10 01` en Manchester)
- **Postambule / EOP** : **`11111`** (~5 symboles hauts continus, ~0,32 ms à `+19,6 kHz`, puis coupure PA)

### 1.3 Adressage Radio (ID RF 24 bits) & Appairage

Chaque équipement K-Link possède un **identifiant radio unique sur 3 octets (24 bits)** inscrit en usine et transmis en clair dans chaque en-tête (`src` et `dst`). Les rôles suivants ont été observés sur une installation complète :

| Exemple d'ID RF | Rôle | Comportement observé |
|---|---|---|
| `AA BB CC` *(ex.)* | Boîtier **Klereo Kompact M9** | Esclave : répond en ~0,2–0,3 ms aux requêtes `5A` ; diffuse `0F` sur changement d'état de sortie |
| `11 22 33` *(ex.)* | Module **Klereo Connect** | Maître : interroge le M9 toutes les ~1,07 s (polling + relais commandes cloud) |
| `DD EE FF` *(ex.)* | **Afficheur déporté** | Reçoit les diffusions `0F` du M9 (les 2 derniers octets peuvent être proches de ceux du M9 sur certaines séries) |
| `44 55 66` *(ex.)* | **Périphérique secondaire** *(optionnel)* | Reçoit `54 cnt 02 3D 00 00 ck` (5×) lors du déclenchement d'un traitement choc |

- La table d'appairage du M9 est lisible dans la réponse `AD` (`@12..20` : M9, afficheur, Connect).
- Toutes les émissions ont utilisé comme `src` l'ID d'un Connect déjà appairé. Le filtrage de `src` et l'appairage restent inconnus (voir §6).

---

## 2. Table des Commandes K-Link

### Commandes de LECTURE (100 % vérifiées)
| Req (`5A`) | Args requête | Rép (`54`) | Longueur `L` | Contenu |
|---|---|---|---|---|
| `05` | `idx(1)` (`0..31`) | `89` | 27 B | Mesures sonde `probes[idx]` |
| `06` | `idx(1)` (`0..31`) | `8A` | 22 B | Config & calibration sonde `probes[idx]` |
| `1E` | `idx(1)` (`0..15`) | `96` | 27 B | État, mode, minuterie, compteurs sortie `outs[idx]` |
| `09` | `idx(1)` (`0..18, 0xFE, 0xFF`) | `8D` | 18 B (42 B pour `0xFE`) | Plages horaires `plans[idx]` |
| `13` | `off(1), len(1)` | `91` | `7 + len` B | Lecture région `params` (256 B, `0x00..0xFF`) |
| `5C` | `off_lo(1), off_hi(1), len(1)` | `B0` | `8 + len` B | Lecture région `ExtraParams` (`0x0000..0x00FF` + `0x0500..0x0513`) |
| `26` | `idx(1)` (`0..15`) | `9A` | 18 B | Alerte de la case `idx` (voir « Alertes » au §3) |
| `25` | `code(1)` | `99` | 7 B | Nombre d'alertes actives (`@4`) |
| `02` | — | `87` | 13 B | Horloge du M9 : `<jour semaine 0=dim> <jour> <mois> <année-2000> <h> <min> <s> <?>` |
| `01` | — | `86` | 15 B | `status` (u32, identique à `AD @21` et au `status` du cloud) + champs non décodés |
| `56` | 23 B (IP Connect, horloge…) | `AD` | 35 B | Keepalive/session → table d'appairage + `status` global |
| *(périodique)* | — | `76` | 15 B | Trame périodique M9→Connect (`54 cnt 0A 76 00..00 AA 02 ck`) |

### Commandes d'ÉCRITURE (niveau de validation par ligne)
| Req (`5A`) | Format (`body` avant `ck`) | Rép (`54`) | Validation |
|---|---|---|---|
| **`04`** (`SetClock`) | `5A cnt 07 04 <dow(0=dim..6=sam)> <jour> <mois> <année-2000> <h> <min> <s>` | `84` (ACK 5 B : `54 cnt 00 84 ck`) | **VÉRIFIÉ RX + TX réel** (`03 10 0C 1A 14 20 11` = mer 16/12/2026 20:32:17 ; écart ramené de 18 s à 1 s) |
| **`0D`** (`SetPlages`) | `5A cnt <1+N> 0D <planIdx> <slots(N)>` (`N=12` standard, `N=36` pour `0xFE` pompe variable) | `84` (ACK) | **VÉRIFIÉ RX + TX réel** (`planIdx=5` modifié `03..00` puis restauré `00..00` + `planIdx=0xFE` 36 B capturé) |
| **`14`** (`WriteParams`) | `5A cnt <2+len> 14 <offset_1B> <len_1B> <raw_bytes_LE(len)>` (symétrique de `0x13`, écrit dans `params[0..255]`) | `84` (ACK) | **VÉRIFIÉ RX + TX réel** (`ConsigneRedox` `700→690→700→710→700` confirmé jusqu'au cloud + `ConsignePH` `7.3→7.4→7.3`, sans blocage `access: 10` !) |
| **`21`** (`SetOut`) | Sans modif flags : `5A cnt 07 21 <outIdx> <mode_state> C0 00 00 00 00`<br>Avec `custFlags`+`recurDate` : `5A cnt 07 21 <outIdx> <mode_state> 80 <flags_lo> <flags_hi> <recur_hi> <recur_lo>` | `AE` (69 B = 16×4 B) + diffusion `0F` | **VÉRIFIÉ RX + TX réel** (éclairage ON/OFF et Minuterie depuis la carte V4, pompe V1/Régulé Auto, `custFlags`/`recurDate` sur Aux 1). Une diffusion `0F` partie juste avant peut remettre l'ancien état : la passerelle relit la sortie 3 s après |
| **`23`** (`SetAutoOff`) | `5A cnt 03 23 <outIdx> <offDelay_lo> <offDelay_hi>` (u16 LE, minutes ; `2..240` sur l'afficheur) | `84` (ACK) | **VÉRIFIÉ RX + TX réel** (`out 0` : `240→239→240` min) |
| **`5B`** (`TraitHold`) | `5A cnt 01 5B <heures>` (pH + Désinfectant) ou `5A cnt 02 5B <heures> <02=pH \| 03=Trait>` (`0` = annuler ; × 60 min → timer RAM, alerte `34`/`0x22`) | `84` (ACK) | **CONFIRMÉ au bit près (firmware M9)** |
| **`5D`** (`WriteExtraParams`) | `5A cnt <3+len> 5D <off_lo> <off_hi> <len> <raw_bytes_LE(len)>` (`offset <= 0x00FF`, symétrique exact de `0x5C` + sauvegarde EEPROM) | `84` (ACK) | **VÉRIFIÉ TX réel** (`AffLight` @0x0012 : `35 → 36 → 35`, relu sur `0xB0`) |

### Commandes d'ÉCRITURE Installateur / Maintenance (confirmées au bit près dans le firmware PIC24 `MKPC213A.klr`)
> [!CAUTION]
> Ces commandes écrivent dans la configuration critique du coffret (relais, sondes, seuils) et son EEPROM. Une erreur peut inverser des relais, fausser le dosage ou couper une sécurité.
>
> *Format extrait du dispatcheur K-Link (`0x09800`) du firmware M9 ; TX réel à valider avec précaution.*

| Req (`5A`) | Format (`body` avant `ck`) | Rép (`54`) | Rôle |
|---|---|---|---|
| **`12`** (`WriteProbeCfg`) | `5A cnt 11 12 <idx(0..31)> <mask(1)> <calib1(i16 LE)> <calib2(i16 LE)> <calib3(i16 LE)> <seuilMin(f32 LE)> <seuilMax(f32 LE)> <0xF0\|type(1)>` *(17 B = miroir exact de `0x8A[4..20]`)* | `84` (ACK) | Écriture complète config sonde (calibration 3 pts + seuils + masque + type ; met aussi à jour `params` + EEPROM) |
| **`74` `sub=00`** (`RenameIO`) | `5A cnt 03 74 00 <outIdx(0..15)> <type_low4>` ou `5A cnt <2+N> 74 00 <outIdx(0..15)> <nom_ASCII(2..32 B)>` | `84` (OK) / `85` (ERR) | Type ou nom personnalisé d'une sortie (`outs[i]`) |
| **`74` `sub=01`** (`SetClone`) | `5A cnt 05 74 01 <outIdx(0..15)> <cloneSrc(0..15 \| bit7=inv)> <dly1> <dly2>` | `84` / `85` | Clonage / asservissement d'une sortie sur une autre |
| **`74` `sub=04`** (`EnableProbe`) | `5A cnt 03 74 04 <probeIdx(0..31)> <0\|1>` | `84` / `85` | Activer (`1`) ou désactiver (`0`) une sonde |
| **`74` `sub=05`** (`SetCalib`) | `5A cnt 06 74 05 <probeIdx(0..31)> <ref_value(f32 LE)>` | `84` / `85` | Étalonnage 1 point d'une sonde (ex. `7.0` pH, `470.0` mV ; `0.0` = reset calibration) |
| **`74` `sub=06`** (`SetSeuils`) | `5A cnt 0A 74 06 <probeIdx(0..31)> <seuilMin(f32 LE)> <seuilMax(f32 LE)>` | `84` / `85` | Modification des seuils Min/Max d'une sonde |
| **`0F`** (`WriteAllOuts`) | `5A cnt 60 0F <16 × 6 B>` *(96 B, miroir de la lecture `0x0E → 0x90`)* | `84` (ACK) | Écriture globale des 16 sorties (`mode`, `map` relais physique, `flags`, `status`) |

### Commandes USB, Sauvegarde/Restauration, Privilège & MAJ Firmware (`MKAF213A.klr` ↔ `MKPC213A.klr`)
> *Extrait et croisé au bit près entre l'afficheur (`MKAF213A.klr`) et le coffret M9 (`MKPC213A.klr`, base `0x08000`) ; TX réel à valider sur matériel.*

| Req (`5A`) | Format (`body` avant `ck`) | Rép (`54`) | Rôle & comportement M9 |
|---|---|---|---|
| **`3A` / `2F`** (`UsbStatus`) | `5A cnt 01 3A <sub(0..3)>` *(ou `2F`)* | `A1` / `2F` | Interroge la clé USB scannée automatiquement par le M9 (`0x2739A`) : `sub=0` = 8 B drapeaux présence (`0x3DDA` clé, `0x3DDC` `FPROFILE.KLR`, `0x3DDD` `MKAF????.KLR`, `0x3DDE` `MKPC????.KLR`) ; `sub=1..3` = noms des fichiers `.KLR` trouvés (33 B) |
| **`31`** (`UsbBackupRestore`) | `5A cnt 02 31 <flags_lo> 00` | `84` (OK) / `85` (ERR) | Nécessite clé USB montée (`0x1B91 b2&b3`). **`01 00`** (`bit 0=1`) : lance **Sauvegarder tout** (`0x11760` → `M9F_%02X%02X.KLR` 4 Mio + `M9P_SAVE.KLR`). **`02 \| ((mode&3)<<3), 00`** (`bit 1=1`) : lance **Restaurer** depuis `M9P_SAVE.KLR` (`0x12424`) puis recharge les paramètres |
| **`30`** (`SetPrivilege`) | `5A cnt 04 30 <u16_le> 00 00` | `84` (ACK) | Synchronise le niveau d'accès actif (`u16_le = (level << 2) \| (flags & 3)`, avec `level` ∈ `{10, 16, 18, 20, 30, 40}`) |
| **`2C` / `2D`** (`FlashInit` / `FlashData`) | `5A cnt <N> 2C <hdr...>` / `2D <chunk...>` | `84` / `80` / `85` | Machine à états OTA (`0x23F7E` / `0x24332`) : initie `"CHERCHE MAJ USB"` / `"RECHERCHE MAJ CONNECT"` et transfère les blocs `.KLR` vers afficheur (`MKAF`) et sous-modules |
| **`34`** (`DelayedReboot`) | `5A cnt 00 34` | `84` (ACK) | Arme le timer de redémarrage (`0x11F8 = 1000 ms`) ; au redémarrage, le bootloader résident (`> 0x28800`, hors `.klr`) vérifie la présence d'un `MKPC????.KLR` sur la clé USB |

### Versions des modules internes (`73` → `B4`)
> *Extrait de `MKAF213A.klr` (écran « versions ») et de `MKPC213A.klr`. Lecture seule, **vérifié en TX réel** sur un M9 `2.10G` (checksums valides). Le Connect ne pose pas cette question : seul l'afficheur le fait, quand on ouvre cet écran.*

- **Requête** : `5A cnt 02 73 <module> <n°>`. Le M9 répond tout de suite avec la dernière valeur connue **et** relaie la question au module : l'afficheur envoie donc deux fois la requête, à 200 ms d'intervalle (500 ms pour K.Therm), et n'utilise que la seconde réponse. La première après un démarrage est vide (26 octets à `00`).
- **`<module>`** : `75` (carte P117) ou `7C` (P124) = électrolyseur, avec `<n°>` `0` ou `1` ; `76` / `80` / `8A` = capteurs « Gen » ; `7D` = K.Therm.
- **Réponse** : `54 cnt 1B B4 <fiche(26)> <n°>` (`L` = 32)

| Octets de la fiche | Contenu |
|---|---|
| `0` / `1` | Numéro de carte (`P%u`, `0` = module absent ou muet) / lettre ASCII de révision |
| `2` / `3` | Bootloader : mineur / majeur |
| `4` / `5` / `6` | Logiciel : mineur / majeur / lettre ASCII (affiché `%u.%02u-%c`) |
| `7..17` / `18..25` | Date (`Mmm jj aaaa`) et heure (`hh:mm:ss`) de compilation, en ASCII |

#### Encodage `<mode_state>` & flags de `SetOut` (`0x21`)
$$\text{mode\_state} = (\text{newState} \ll 4) \mid (\text{newMode} \ \& \ \text{0x0F})$$

- **Modes (`newMode`, nibble bas)** : `0`=Manuel, `1`=Plages horaires, `2`=Minuterie/Éco, `3`=Régulation, `4`=Synchro filtration (Clone), **`5`=Traitement choc (`MODE_SPECIAL`)**, `6`=Maintenance/Test, `8`=Impulsion, `9`=Automate *(sortie 4 Chauffage : `0`=Arrêt, `1`=Auto, `2`=Refroidissement, `3`=Chauffage)*.
- **États (`newState`, nibble haut)** :
  - Sortie binaire en Manuel : `0`=OFF, `1`=ON.
  - Pompe variable (`outIdx=1`, `PumpMaxSpeed=4`) en Manuel : `0`=Arrêt, `1..4`=Vitesses 1..4.
  - Tout mode non-Manuel : `2`=AUTO (traitement choc : voir ci-dessous).
- **Traitement choc** (sortie `3`, mode `5`, état `0`) : `21 03 05 80 <flags> <recurDate>` avec `flags = (flags & ~0x0008) | 0x0010`. Le bit `4` demande le départ : le M9 l'efface, arme `ChocTimer` (24 h), met le bit `3` (« en cours ») et passe la sortie en `0x15` (`MKPC213A` @`0x5EC4`). Sans le bit `4`, seul le mode change. L'afficheur (`MKAF213A` @`0x66514`) envoie la même trame, puis propose de couper le correcteur pH : c'est une suspension séparée (`5B <h> 02`).
- **Octets 6..10** : `C0 00 00 00 00` = conserver les `flags` et `recurDate` actuels ; `80 <flags_lo> <flags_hi> <recur_hi> <recur_lo>` = appliquer `custFlags` (u16 LE) et `recurDate` (u16 BE).
- **Exemples validés** :
  - Éclairage ON (`out=0`) : `21 00 10 C0 00 00 00 00` (vérifié TX : 7,6 W → 43,4 W)
  - Éclairage OFF (`out=0`) : `21 00 00 C0 00 00 00 00` (vérifié TX : 43,4 W → 7,5 W)
  - Filtration Vitesse 1 (`out=1`) : `21 01 10 C0 00 00 00 00` (vérifié TX : 7,5 W → 186,1 W)
  - Filtration Régulé Auto (`out=1`) : `21 01 23 C0 00 00 00 00` (vérifié TX : 186,1 W → 7,5 W)
  - Filtration Plages Horaires (`out=1`) : `21 01 21 C0 00 00 00 00` (vérifié RX)
  - Aux 1 avec `custFlags=0x19E0`, `recurDate=0x1234` : `21 05 00 80 E0 19 12 34` (vérifié RX)
- ⚠️ **Garde-fou sécurité** : ne jamais écrire sur les sorties dosage chimique (`2`=pH-, `3`=Désinfectant, `8`=Floculant, `15`=Hybride) sans intention explicite.

---

## 3. Formats Détaillés des Réponses

### `89` — Mesures sondes (27 B, 7/7 sondes vérifiées)
| Octets | Type | Champ |
|---|---|---|
| `4` | u8 | `index` (`1`=Air, `6`=Bidon pH, `7`=Bidon Chlore, `8`=Volet (contact tout ou rien × 100 : `0` ouvert, `100` fermé ; le M9 teste `> 50`), `16`=Eau, `17`=pH, `18`=Redox) |
| `5..7` | 3 B | flags (`02 00 00` câblée / `46 00 00` sans fil ou binaire) |
| `8..11` | f32 LE | `directValue` (`-1000.0` = absente) |
| `14..15` | u16 LE | `directTime` (s) |
| `16..19` | f32 LE | `filteredValue` (valeur retenue cloud/HA) |
| `20..21` | u16 LE | `filteredTime` (s) |
| `22..25` | f32 LE | `lastDirectValue` |

### `8A` — Config & calibration sondes (22 B, 7/7 vérifiées)
| Octets | Type | Champ |
|---|---|---|
| `4` | u8 | `index` |
| `5` | u8 | mask (`0x0F` active, `0x01` air) |
| `6..7` | i16 LE | `calib1` |
| `8..9` | i16 LE | `calib2` |
| `10..11` | i16 LE | `calib3` |
| `12..15` | f32 LE | `seuilMin` |
| `16..19` | f32 LE | `seuilMax` |
| `20` | u8 | `0xF0 \| type` (`1`=Air, `3`=pH, `4`=Redox, `5`=Eau, `6`=Pression, `12`=Bidon, `13`=Volet, `14`=Chlore) |

**Volet (sonde `8`)** : `calib1` n'est pas un étalonnage mais un champ de configuration *(lu dans `MKPC213A`)* : bit `0` = inversion de polarité du contact ; bits `7..6` = entrée « mouvement » (`0` = désactivée). La position n'est pas mesurée : le M9 multiplie l'état du contact par 100.

### `96` — Sorties (27 B, 9/9 sorties actives vérifiées)
Index : `0`=Éclairage, `1`=Filtration, `2`=pH-, `3`=Désinfectant, `4`=Chauffage, `5..7,9`=Aux 1..4, `8`=Floculant, `15`=Hybride.

- Avec un électrolyseur, la sortie `3` le pilote sans relais (`map` = `31`) : elle existe quand même, et son mode porte le traitement choc.
- L'application Klereo ne montre jamais la sortie `15` : son mode est affiché « Auto », asservi au traitement (`app.js`, `SCHED_TRAIT2`). Le bloc Traitement indique la source hybride avec `flags` bits `13..14`.
- `map` ≠ `31` ne suffit pas à dire qu'une sortie est déclarée : le cloud peut omettre une sortie câblée (le floculant `8` sur une installation vue). La règle du cloud reste inconnue.

| Octets | Type | Champ |
|---|---|---|
| `4` | u8 | `index` |
| `5` | u8 | bits 0–2 : `mode` ; bits 3–5 : état (`0` arrêt, `1` marche, `2`–`4` vitesses) |
| `6` | u8 | bits 0–4 : `map` (relais physique, `31` = non mappé) ; bits 5–7 : vitesse en cours de la pompe |
| `7` | u8 | bit 7 : bit 3 du `mode` (Impulsion = `8`) ; bit 6 : toujours `1` dans les captures |
| `8..9` | u16 LE | `flags` (bit 0 = état physique ON/OFF) |
| `10..11` | u16 LE | `offDelay` (min) |
| `12..13` | u16 LE | `offTimer` : minutes restantes, décomptées seulement en mode `2` (Minuterie) ; sinon durée complète |
| `14..17` | u32 LE | `totalTime` (s) |
| `18..21` | u32 LE | `todayTime` (s) |
| `22..23` | u16 LE | `recurDate` |
| `24..25` | u16 LE | `cloneSrc` |

Exemples réels sur l'éclairage (octet `5`) : `00` arrêt, `08` marche manuelle, `02` minuterie en attente, `0A` minuterie en marche, `09` plages horaires en marche ; Impulsion = `08` avec l'octet `7` à `C0`.

### `AE` — Réponse à `SetOut` (69 B = 16 × 4 B)

| Octets (par sortie) | Champ |
|---|---|
| `0..1` | `flags` u16 LE (bit 0 = état physique) |
| `2` | comme l'octet `6` de `96` |
| `3` | bits 0–3 : `mode` ; bits 4–6 : état ; bit 7 : rôle inconnu |

En `SetOut`, l'état `2` (« auto ») choisit le mode sans démarrer la sortie : en Minuterie, seul l'état `1` lance le décompte (vérifié en TX réel sur l'éclairage).

**Filtration en mode `2` (« Lavage » sur l'afficheur, « Contre-lavage » dans HA)** : fait tourner la pompe pendant `offDelay` minutes, pour une vidange ou un lavage manuel. L'afficheur `MKAF213A` règle d'abord la durée (`23`), puis envoie `21 01 12` (@`0x7190A`).
> ⚠️ Déduit du firmware, **jamais essayé sur une vraie piscine**. Ce mode met la pompe en marche. Il ne pilote pas de vanne automatique : d'après la notice Klereo 980063 V4 (§ 6.5), une vanne BESGO se branche sur un auxiliaire en mode Minuterie (2 min conseillées).

### `8D` — Plages horaires (11/11 vérifiées octet pour octet)
- `idx` (numérotation différente des sorties, lue dans le code du site Connect) : `0` Éclairage, `1` Filtration, `2` Hybride, `3` Désinfectant, `4` Floculant, `5..7` Aux 1..3, `8` Aux 4, `16` interdiction chauffage et `17` interdiction filtration (bit à `1` = interdit), `18` Écrémage (vitesse de la fonction `15`), `254` filtration par vitesse, `255` filtration calculée en mode régulé (sans vitesse : c'est celle de la fonction `1` Régul On).
- `idx` standard : `@5..16` (12 B = 96 bits, 1 bit/15 min).
- `idx = 0xFE` : sur une pompe à vitesse variable, le M9 répond `FE` à la requête `09 01` (plan filtration). `@5..40` (36 B = 288 bits, 3 bits/15 min = vitesse pompe variable).

### `9A` — Alertes (18 B)
Le M9 a 16 cases. Une nouvelle alerte prend la **première case libre** et la libère (code `0`) quand elle se termine : il faut lire les 16 cases, pas seulement la première.

| Octets | Type | Champ |
|---|---|---|
| `4` | u8 | case (`0..15`) |
| `5..6` | u16 LE | code (`0` = case libre) |
| `7..8` | u16 LE | paramètre (voir sous la table) |
| `11..12` | 2 B | catégorie (rôle exact inconnu) |
| `13..14` | u16 LE | dizaines de minutes depuis le 1er janvier à 0 h (vérifié : alerte 34 provoquée et lue à l'heure du M9) |
| `15` | u8 | année - 2000 |

*Codes et sens lus dans l'écran « Messages » de l'afficheur (`MKAF213A`, table de 68 textes), recoupés avec la notice Klereo 980063 V4 (chapitre 16).*

*Le cloud ne montre pas toutes les alertes actives du M9.*

| Code | Alerte | Code | Alerte |
|---:|---|---:|---|
| 1 | Capteur HS | 2 | Configuration des relais incorrecte |
| 3 | Sondes pH et Redox inversées | 5 | Pile faible |
| 6 | Étalonnage | 7 | Seuil minimum |
| 8 | Seuil maximum | 10 | Sonde non reçue |
| 11 | Hors-gel | 13 | Consommation d'eau excessive |
| 14 | Fuite d'eau | 21 | Défaut mémoire interne |
| 22 | Problème de circulation d'eau | 23 | Plages de filtration insuffisantes |
| 25 | pH élevé, désinfectant inefficace | 26 | Filtration sous-dimensionnée |
| 28 | Régulation arrêtée | 29 | Filtration en arrêt manuel |
| 30 | Mode installation | 31 | Traitement choc |
| 34 | Régulation suspendue ou désactivée | 35 | Maintenance |
| 36 | Limite d'injection journalière atteinte | 37 | Multicapteur en panne |
| 38 | Liaison électrolyseur perdue | 39 | Problème brome |
| 40 | Électrolyseur | 41 | Liaison pompe à chaleur perdue |
| 42 | Configuration des sondes incohérente | 43 | Électrolyseur en mode sécurité |
| 44 | Maintenance pompe doseuse | 45 | Appairage non effectué |
| 46 | Pas de débit d'eau d'analyse | 47 | Configuration du volet incohérente |
| 48 | Filtration non contrôlée | 49 | Horloge à vérifier |
| 50 | Pompe à chaleur | 51 | Pompe à chaleur |
| 52 | Pompe à chaleur | 53 | Liaison pompe de filtration perdue |
| 54 | Pompe de filtration | 55 | Multicapteur Gen3 ou Gen5 absent |
| 56 | Traitement non supervisé | 57 | Multicapteur Gen3 ou Gen4 absent |
| 58 | Configuration de la pompe incorrecte | 59 | Module de mesure de consommation |
| 60 | Afficheur de la pompe verrouillé | 61 | Défaut pompe à chaleur |
| 62 | Pompe de filtration inconnue | 63 | Liaison balance perdue |
| 64 | Injection hors tolérance | 65 | Injection sans débit |
| 66 | Balances permutées | 67 | Balance non étalonnée |

**Paramètre** selon le code *(afficheur @`0x56076`)* :
- `1`, `7`, `8`, `10`, `13`, `14` : n° de sonde.
- `5` (pile) et `45` (appairage) : appareil radio. `0` multicapteur Gen1, `1` air extérieur, `2` électrolyseur Klereo 1, `3` pompe à chaleur, `4` électrolyseur Klereo 2, `5` multicapteur Gen2, `6` / `7` air extérieur 2 / 3, `8..14` températures 4 à 10.
- `6` : `0` pH, `1` désinfectant. `36` : `3` pH, `4` désinfectant. `35` : n° de sortie.
- `40` (électrolyseur) : `0` cellule, `1` sécurisé, `2` redox saturé, `3` surchauffe, `4` alerte gaz, `5` cellule en court-circuit, `6` cellule non connectée, `7` manque de sel, `8` trop de sel, `9` trop froid, `10` défaut ventilateur, `11` courant limité, `12` réglage faible, `13` problème de connexion.
- `54` (pompe) et `50..52`, `61` (pompe à chaleur) : champ de bits, un bit par défaut.

### `AD` — Session & statut global (35 B, vérifié)
- `@4..7` : versions du coffret M9 = `<carte> <n° logiciel> <lettre ASCII> <boot, octet bas>` (ex. `77 D5 41 37` = P119, `213A`, boot `311 & 0xFF`)
- `@8..11` : versions de l'afficheur, même format (ex. `78 D5 41 37` = P120, `213A`, boot 311) — *concordance vérifiée avec `tabHW/tabSW/tabBoot` et `affHW/affSW/affBoot` du cloud*
- `@12..20` : table d'appairage 3×3 B (ex. `AA BB CC` M9, `DD EE FF` afficheur, `11 22 33` Connect)
- `@21..24` : `status` global (u32 LE). Contacts du coffret *(lus dans `MKPC213A` @0x08320 et dans l'écran « Etat des entrées » de `MKAF213A`)* : l'ordre des bits n'est **pas** alphabétique.

| Entrée | Bit de `status` | Rôle configuré | Où le lire |
|---|---|---|---|
| Flowswitch câblé au **multicapteur** Gen3 / Gen4 | `4` | Liste « contact » | `PoolConfig` bits `16..18` (`CfgFSTab`) |
| Contact multicapteur Gen1 / Gen2 | `2` / `3` | Liste « contact » | `PoolConfig` bits `19..21` (`CfgFSMC1`) / `22..24` (`CfgFSMC2`) |
| `AB` | `10` | Liste « contact » | `PoolConfig` bits `25..27` (`CfgFSAB`) |
| `CD` | `8` | Bidon **désinfectant** (fixe) | Sonde `7` installée |
| `EF` | `9` | Bidon **pH** (fixe) | Sonde `6` installée |
| `YZ` | `5` | Mouvement couverture ou bidon floculant | Sonde `8`, `calib1` bits `7..6` = `1` (direct) ou `2` (inversé) ; sonde `23` installée |
| `GH` (230 V) | `11` | Liste « 230 V », ou mouvement couverture si `calib1` bits `7..6` = `3` | `flags` de la sortie `0` (Éclairage), bits `4..6` |
| `IJ` (230 V) | `12` | Liste « 230 V » | `flags` de la sortie `5` (Aux 1), bits `4..6` |

- Le bit `4` n'est pas une borne du M9 : il arrive dans la trame de mesure du multicapteur (pH `17`, Redox `18`), même si l'application Klereo l'appelle « Flowswitch coffret ». Cette trame fournit aussi les bits `6` / `7` = débit 1 / 2 (`FlowDeb1` / `FlowDeb2`), selon `CfgDeb1` / `CfgDeb2`.
- Liste « contact » : `0` Non utilisé, `1` Protection pompe, `2` Valide traitement, `3` Valide analyse, `4` Couverture, `5` Test.
- Liste « 230 V » : `0` Va et vient, `1` Bouton poussoir, `2` Interdit la filtration, `3` Force la filtration, `4` Autorise la filtration, `5` Filtration esclave, `6` Relecture filtration, `7` Relecture filtration M1.
- Libellés : application web Klereo. `PoolConfig` et `flags` relus par radio, identiques au cloud. Le lien `YZ` ↔ bidon floculant est déduit du message « Conflit YZ! Floc/Mvt. » de l'afficheur.

---

## 4. Table Complète `params` (`0x13` → `0x91`, 256/256 octets, champs non nuls vérifiés)

> Les champs `90`, `98` et `188..241` valaient presque tous zéro dans les captures : leur place et leur type viennent du firmware `MKPC213A` (addition des temps du jour aux totaux @`0x1540E`, lancement du choc @`0x5EC4`, électrolyseur @`0x5486`). Ils restent à confirmer avec de vraies valeurs.

| Off | Type | Champ | Off | Type | Champ |
|---:|---|---|---:|---|---|
| 0 | u8 | `ParamVersion` | 132 | f32 | `RegulTemperature` |
| 1 | u8 | `Elec_Throttle` | 136 | f32 | `RegulDuree` (h) |
| 2 | u8 | `VolumeEau` (m³) | 140 | f32 | `ChloreChocOffset` |
| 3 | u8 | `DebitPompe` | 144 | u8 | `RegTempMin` |
| 4 | u8 | `HeatControlTime` *(¼ h, max `48` = 12 h, `255` = désactivé)* | 145 | u8 | `RegTemp1` |
| 5 | u8 | `MaxFilterTime` *(¼ h, `32..96` = 8 à 24 h sur l'afficheur)* | 146 | u8 | `RegTemp2` |
| 6 | f32 | `ConsigneChlore` | 147 | u8 | `RegTempMax` |
| 10 | f32 | `ConsignePH` | 148 | u8 | `RegDuree` |
| 14 | f32 | `ConsigneRedox` | 149 | u8 | `RegCoef1` |
| 18 | f32 | `ConsigneEau` | 150 | u8 | `RegCoef2` |
| 22 | f32 | `CleanFilter` | 151 | u8 | `RegFlags` |
| 26 | f32 | `SeuilHorsGel` | 152 | u16 | `HorsGelTMax` |
| 30 | f32 | `EauMin` | 154 | u16 | `HorsGelTOn` |
| 34 | f32 | `EauMax` | 156 | u16 | `VolumePH_PerDay` |
| 38 | f32 | `pHMin` | 158 | u16 | `VolumeTrait_PerDay` |
| 42 | f32 | `pHMax` | 160 | f32 | `PressureSecurite` |
| 46 | f32 | `OrpMin` | 164 | u32 | `PoolConfig` |
| 50 | f32 | `OrpMax` | 168 | u8 | `Oxy_TempRef1` |
| 54 | f32 | `AirMin` | 169 | u8 | `Oxy_TempRef2` |
| 58 | f32 | `AirMax` | 170 | u8 | `Oxy_BesoinRef1` |
| 62 | f32 | `PressureMin` | 171 | u8 | `Oxy_BesoinRef2` |
| 66 | f32 | `PressureMax` | 172 | f32 | `Oxy_Coef1` |
| 70 | u8 | `PHMinus_Concentration` | 176 | f32 | `Oxy_Coef2` |
| 71 | u8 | `PHMinus_Debit` | 180 | u16 | `Oxy_H2O2` |
| 72 | u16 | `PHMinus_Cycle` | 182 | u16 | `VolumeFloc_PerDay` |
| 74 | u16 | `PHMinus_MaxDay` | 184 | u16 | `Filtration_CurrentTime` |
| 76 | u32 | `PHMinus_TotalTime` (s) | 186 | u16 | `Filtration_OffTime` (s) |
| 80 | u32 | `Regul_MaxPH` (entier `24`) | 188 | u32 | `Filtration_TodayTime` (s) |
| 84 | u8 | `Chlore_Concentration` | 192 | u16 | `PHMinus_TodayTime` (s) |
| 85 | u8 | `Chlore_Debit` | 194 | u16 | `PHMinus_TOn` (s) |
| 86 | u16 | `ElectroChlore_Cycle` | 196 | u16 | `ElectroChlore_TodayTime` (s) |
| 88 | u16 | `ElectroChlore_MaxDay` | 198 | u16 | `ElectroChlore_TOn` (s) |
| 90 | u32 | `ElectroChlore_TotalTime` (s) | 200 | u8 | `Chlore_MaxCycle` |
| 94 | u8 | `CfgSalt` | 201 | u8 | `Dummy` |
| 95 | u8 | `MidJour1` | 202 | u16 | `Chauff_TodayTime` (s) |
| 96 | u16 | `Chauff_Cycle` | 204 | u16 | `Chauff_TOn` (s) |
| 98 | u32 | `Chauff_TotalTime` (s) | 206 | u32 | `ChocTimer` (s, `86400` au lancement) |
| 102 | u32 | `Filtration_TotalTime` (s) | 210 | f32 | `RegRedoxSlope` |
| 106 | u16 | `Elec_ProdMini` | 214 | u16 | `SuspendHorsGelTimer` |
| 108 | u16 | `Elec_ProdNormal` | 216 | u16 | `TimePH_ToPush` |
| 110 | u16 | `Elec_ProdMaxi` | 218 | u16 | `TimeTrait_ToPush` |
| 112 | u8 | `Elec_TMini` | 220 | u16 | `Elec_TimeRemain` (max `1440`) |
| 113 | u8 | `Elec_TMaxi` | 222 | f32 | `PressureOffset` |
| 114 | u8 | `Elec_TOff` | 226 | u32 | `Elec_GramReq` (mg) |
| 115 | u8 | `Elec_TempRef` | 230 | u32 | `Elec_CycleTimer` |
| 116 | u16 | `Elec_ProdRef` | 234 | u32 | `Elec_GramDone` (mg, cumul production × durée / 3600) |
| 118 | f32 | `Elec_Coef` | 238 | u32 | `Unused` |
| 122 | u8 | `Elec_ChocRatio` | 242 | f32 | `ChlMin` |
| 123 | u8 | `Elec_CouvRatio` | 246 | f32 | `ChlMax` |
| 124 | u16 | `Elec_Mode` | 250 | u16 | `Measure_CurrentTime` |
| 126 | u8 | `Elec_TempSecurity` | 252 | u16 | `Measure_OffTime` (s) |
| 127 | u8 | `Elec_InteriorRatio` | 254 | u16 | `TimeFloc_ToPush` |
| 128 | u16 | `Elec_ORPSecurity` | | | |
| **130** | **u16** | **`RegulModes`** : `PoolMode` (b0..3), `TraitMode` (b4..7), `pHMode` (b8..11), `HeaterMode` (b12..15) | | | |

---

## 5. Table Complète `ExtraParams` (`0x5C` → `0xB0`, 117/118 champs vérifiés ; `MidHiv` @227 absent de la capture)

### Bloc `0x0000..0x00FF` (256 octets)
| Off | Type | Champ | Off | Type | Champ |
|---:|---|---|---:|---|---|
| 0 | u8 | `ExtraVersion` | 91 | u16 | `HybChl_MaxDay` |
| 1 | u8 | `VFOutsCount` | 93 | u16 | `HybChl_TodayTime` (s) |
| 2..6 | 5×u8 | `VF0Map..VF4Map` | 95 | u32 | `HybChl_TotalTime` (s) |
| 7 | u32 | `VFSpeed1` | 99 | u8 | `HybResult` |
| 11 | u32 | `VFSpeed2` | 100..102 | 3×u8 | `TempA`, `TempC`, `TempR` |
| 15 | u8 | `AffVersion` | 103 | u32 | `KLRFlags` |
| 16..20 | 5×u8 | `AffLang`, `AffContrast`, `AffLight`, `AffSound`, `AffPriv` | 107 | u16 | `CellVoltage` |
| 21 | u16 | `AffEEPFlags` | 109 | u16 | `CellIntensity` |
| 23 | u16 | `AffIdent` | 111 | u16 | `GazVoltage` |
| 31 | u16 | `Debit1.CfgDeb1` | 113 | u32 | `CellLifetimeNormal` |
| 33..34 | 2×u8 | `Debit1.SecOutMap1`, `RefillOutMap1` | 117 | u32 | `CellLifetimeReverse` |
| 35..38 | 2×i16 | `Debit1.SeuilMin1`, `SeuilMax1` | 121 | u32 | `ElecLifetime` |
| 39..44 | 3×u16 | `Debit1.SecVolume1`, `LeakVolume1`, `LeakReset1` | 125 | u16 | `ColorChangeDly` |
| 45 | f32 | `Debit1.PulsesTotal1` | 127 | u16 | `ColorSyncDly` |
| 49 | u8 | `Debit1.FillTimeout1` | 159..164 | u8,u8,u16,u16 | `P1CfgFlags`, `P1DevAddr`, `P1CustomReg`, `P1SpareCfg` |
| 50..57 | 2×f32 | `Debit1.PulsesCurrent1`, `TimeCurrent1` | 165..170 | u8,u8,u16,u16 | `P2CfgFlags`, `P2DevAddr`, `P2CustomReg`, `P2SpareCfg` |
| 58 | u16 | `Debit1.RecurFill1` | 171..176 | u8,u8,u16,u16 | `P3CfgFlags`, `P3DevAddr`, `P3CustomReg`, `P3SpareCfg` |
| 60 | u8 | `Debit1.FillVolume1` | 177 | u32 | `VFSpeed3` |
| 61 | u16 | `Debit2.CfgDeb2` | 181 | u32 | `VFSpeed4` |
| 63..64 | 2×u8 | `Debit2.SecOutMap2`, `RefillOutMap2` | 185..192 | 4×u16 | `DlyFlow`, `DlyEau`, `DlyPH`, `DlyTrait` |
| 65..68 | 2×i16 | `Debit2.SeuilMin2`, `SeuilMax2` | 193 | u16 | `AdPHFlg` |
| 69..74 | 3×u16 | `Debit2.SecVolume2`, `LeakVolume2`, `LeakReset2` | 195..199 | 5×u8 | `AdPHT1..5` |
| 75 | f32 | `Debit2.PulsesTotal2` | 200..204 | 5×i8 | `AdPHG1..5` |
| 79 | u8 | `Debit2.FillTimeout2` | 205..209 | 5×i8 | `AdPHL1..5` |
| 80..87 | 2×f32 | `Debit2.PulsesCurrent2`, `TimeCurrent2` | 210 | u16 | `AdTrFlg` |
| 88 | u16 | `Debit2.RecurFill2` | 212..216 | 5×u8 | `AdTrT1..5` |
| 90 | u8 | `Debit2.FillVolume2` | 217..221 | 5×i8 | `AdTrG1..5` |
| | | | 222..226 | 5×i8 | `AdTrL1..5` |
| | | | 227 | u8 | `MidHiv` |

### Bloc `0x0500..0x0513` (télémétrie pompe variable temps réel, 20 octets)
| Off | Type | Champ | Notes |
|---:|---|---|---|
| `0x0500` (1280) | u16 LE | `PmpTimeout` | Compteur 1 s |
| `0x0502` (1282) | u16 LE | `PmpStatus` | Statut pompe |
| `0x0504` (1284) | i16 LE | `PmpWatts` | `-1` (cloud `-1000`) si arrêtée/hors ligne |
| `0x0506` (1286) | u16 LE | `PmpRPM` | Vitesse RPM |
| `0x0508` (1288) | u8 | `PmpFlow` | Débit |
| `0x0509` (1289) | u8 | `PmpSpeed` | Vitesse demandée |
| `0x050A` (1290) | u16 LE | `PmpError` | Code erreur (`0x8000` = `32768`) |
| `0x050C` (1292) | u16 LE | `PmpRunningSpeed` | Vitesse (%), pompe KlereoFlô seulement (non rempli pour une Pentair). Place de ces champs lue dans `MKPC213A` @`0x9152` |

### Décodage complet du paramétrage Pompe à Vitesse Variable (`VF*`, modifiable via `0x5D` + `0x0D`)
Tous les registres de configuration pompe sont situés dans `ExtraParams[0x0001..0x00B8]` (donc **lisibles via `0x5C` et modifiables via `0x5D`**) ; le planning horaire par vitesse utilise `0x09 01` / `0x0D 0xFE` :

1. **`VFOutsCount` (`@0x0001`, u8)** :
   - `bits 5..3` = type de connexion pompe : `0` = Relais (`PUMP_WIRED`), `1` = **Bus KlereoFlô** (`PUMP_AQUAGEM`), `2` = Bus Pentair (`PUMP_PENTAIR`), `7` = Non gérée.
   - `bits 2..0` = nombre de sorties VF (`speed_cnt = (VFOutsCount & 7) - VF0IsOnOff`).
   - `bit 6` = Mode IH (`isPumpFlags(3)`), `bit 7` = Mode débit (`isPumpFlags(5)`).
2. **`VF0Map..VF4Map` (`@0x0002..0x0006`, 5× u8)** :
   - Si `VF0IsOnOff = 1` (`VFSpeed1 bit 31`) : `VF0Map` (`@0x0002`) = index relais contacteur d'alimentation (`0`=M1-M2, `1`=V1-V2, `2`=S-SN, `3`=R-RN, `4`=P-Q, `5`=LC-LO-LF, `6`=MC-MO-MF, `7`=T1-T2, `8`=K-KN).
   - Sur pompe **Bus KlereoFlô (`PUMP_AQUAGEM`)** : **`VF1Map..VF4Map` (`@0x0003..0x0006`) = consigne de vitesse en `%` pour `VF1..VF4`** (plage UI `30..120 %`, pas `5 %` ; si `VF0IsOnOff = 0`, décalé sur `VF0Map..VF3Map`).
   - Sur pompe **Relais (`PUMP_WIRED`)** : index de relais physique pour chaque vitesse.
3. **`VFSpeed1` (`@0x0007`), `VFSpeed2` (`@0x000B`), `VFSpeed3` (`@0x00B1`), `VFSpeed4` (`@0x00B5`) — 4× u32 LE** :
   - **Bits 30–31 (drapeaux options pompe)** : `VFSpeed1 b31` = Contacteur d'alim (`VF0IsOnOff`), `VFSpeed1 b30` = Délais VF1-Arrêt, `VFSpeed2 b31` = Auto-amorçage, `VFSpeed2 b30` = Relais VFmax seulement, `VFSpeed3 b30` = Réservé.
   - **Bits 0–29 (10 champs × 3 bits par mot = 32 fonctions `0..31`, valeur `0`=OFF, `1..4`=VF1..VF4)** :
     - `VFSpeed1` (`0..9`) : `0` Régul Off, `1` Régul On, `2` Chauffage (min), `3` Désinfectant (min), `4` Choc (min), `5` pH (min), `6` Lavage (min), `7` Couverture fermée (min), `8` Couverture fermée (max), `9` Mouvement couverture (max).
     - `VFSpeed2` (`10..19`) : `10` Contrôle externe (min), `11` Hors-gel (min), `12` Éclairage (min), `13` Aux1 (min), `14` Surveillance Nuit, `15` Écrémage (min), `16` Sécurité pompe (à partir de), `17` Mesure (à partir de), `18` Débordement (min), `19` Fonctions avancées (min).
     - `VFSpeed3` (`20..29`) : `20` Mouvement couverture (min), `21` Éclairage (max), `22` Aux1 (max), `23` Aux2 (min), `24` Aux2 (max), `25` Aux3 (min), `26` Aux3 (max), `27` Aux4 (min), `28` Aux4 (max), `29` Maintenance (min).
     - `VFSpeed4` (`30..31`) : `30` Couverture ouverte (min), `31` Couverture ouverte (max).
4. **Planning horaire des vitesses (`0x8D idx=0xFE` / `0x0D 0xFE`)** : 36 octets = 96 quarts d'heure × 3 bits LSB-first (`0`=OFF, `1..4`=VF1..VF4).

---

## 6. Commandes & Éléments Restant à Capturer / Valider (optionnel)

| Élément | Ce qu'on sait | Ce qu'il reste à faire |
|---|---|---|
| **Connect débranché** (ID déjà appairé) | Jamais testé | Interroger le M9 (`05/06/1E/09/13/5C/26`), écrire (`21/14/5D`), voir si `56` est nécessaire |
| **Sans aucun Connect** | Inconnu | Lire `1E` avec un `src` non appairé ; si refus, capturer l'appairage |
| **Traitement choc** (`21`, sortie 3, mode 5) | Trame et effet lus dans les deux firmwares et le site (§2). Vu en réception : mode `15`, `status += 0x1002`, diffusion `3D` | Émettre en réel, puis rétablir le mode 3 |
| **Mise à jour par radio** (`MKPC` / `MKAF`) | M9 = PIC24/dsPIC33. `.klr` = `u32 len` + flash non chiffrée + 14 octets. 5 sources (`USB`, `PC-DIAG`, `Android`, `Connect`, `Wi-Fi`), réponses `84` OK / `80` occupé / `85` erreur, relais par blocs `9C` (104 octets). Bootloader `3.11` absent du fichier (`> 0x28800`) | Capturer une vraie session `FlashInit`. La clé USB reste bien plus sûre |
| **Maintenance** (`12`, `74`, `0F`) | Formats lus dans le firmware (§2) | Émettre sur un réglage non critique, puis restaurer |
| **`76`** | Trame périodique M9 → Connect | Rôle à identifier |
| **`3D`** | M9 → périphérique secondaire, 5 fois au lancement d'un choc | Destinataire à identifier |
| **Champs de bits** | `status` (contacts : voir `AD` ; bit `1` vu pendant un choc), `PoolConfig` (`params @164`), `KLRFlags` (`ExtraParams @103`) | Finir le décodage |
| **Sonde air sans fil** | — | Écouter 20 à 30 min pour voir si elle émet directement |

---

## 7. Annexe — Niveaux d'Accès Cloud Klereo (`PRIV_*`) & Conversions

### Niveaux du site Klereo
Extraits du site (`app-min.js`) et de `jeedom-klereo`. Chaque niveau inclut les précédents. **Le M9 n'applique aucune de ces restrictions par radio.**

| Niveau | Constante | Ajoute |
|---:|---|---|
| 0 | `PRIV_NONE` | Aucun accès |
| 5 | `PRIV_READ` | Lecture seule |
| 10 | `PRIV_USER` | Éclairage, filtration, chauffage, auxiliaires (`5..7`, `9..14`), plages, minuteries, horloge, consigne eau |
| 16 | `PRIV_ADVUSER` | Consignes pH, Redox, chlore, `CleanFilter`, affichage des forçages |
| 20 | `PRIV_PRO` | Sorties de dosage, `SetSeuils`, `SetCalib`, `SetTankVolume`, `TraitHold`, interdiction filtration, plages chauffage, redémarrages (`RazCof` / `RazAff`) |
| 22 | `PRIV_ADVPRO` | Mode test (`6`), courbe de filtration (`RegDuree`, `RegTempMin/1/2/Max`, `RegCoef1/2`), `Chlore_Debit`, historiques, `PmpWatts`, `PmpRPM` |
| 25 | `PRIV_COM` | Listes brutes `params` / `ExtraParams`, `PHMinus_Concentration`, offsets de calibration, redémarrage du Connect |
| 30 | `PRIV_SAV` | Mises à jour à distance, réglages usine électrolyseur et chlore, `TraitMode`, sondes `Air2..10`, températures internes |
| 40 | `PRIV_BE` | Tout : `cycles`, `PressureOffset`, coefficients `Oxy` / `Elec`, bornes, sous-modules, affectation des sorties, debug |

### Niveaux de l'afficheur (`AffPriv`, `ExtraParams[20]`)
`10` Client, `16` Avancé, `18` Piscinier, `20` Expert, `30` S.A.V., `40` B.E. Le détail est dans l'[architecture](ESPHOME_HA_ARCHI.md#niveaux-daccès). Un niveau élevé aux boutons dure 30 min. Les flèches s'arrêtent à `30` ; `40` demande une touche dédiée (`0x1DAE` bit 1).

### Valeurs d'énumération `RegulModes` (`params @130`) & formules de consommation
- **`PoolMode` (b0..3)** : `0`=Arrêt, `1`=Éco, `2`=Confort, `4`=Hivernage, `5`=Installation.
- **`TraitMode` (b4..7)** : `0`=Aucun, `1`=Chlore liquide, `2`=Électrolyseur, `3`=Électrolyseur KL1, `4`=Oxygène actif, `5`=Brome, `6`=Électrolyseur KL2, `8`=Électrolyseur KL3.
- **`pHMode` (b8..11)** : `0`=Aucun, `1`=pH-Minus, `2`=pH-Plus.
- **`HeaterMode` (b12..15)** : `0`=Aucun, `1`=PAC/réchauffeur ON/OFF, `2`=PAC EasyTherm, `3`=Chauffage ON/OFF sans consigne, `4`=Autre PAC (KlereoTherm/InoPac).
- **Conversions consommation** :
  - pH- jour (mL) = `PHMinus_TodayTime * PHMinus_Debit / 36` ; total (L) = `PHMinus_TotalTime * PHMinus_Debit / 36000`
  - Désinfectant / Hybride jour (mL) = `(HybChl|ElectroChlore)_TodayTime * Chlore_Debit / 36` ; total (L) = `..._TotalTime * Chlore_Debit / 36000`
  - Électrolyseur : production du jour (g) = `Elec_GramDone / 1000` (même calcul que l'application web)
  - Durées filtration / chauffage (h) = `..._Time / 3600`


