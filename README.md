# Nidlo — niveau de cuve et alertes Telegram

**Savoir combien d'eau il reste dans sa cuve (à peu près), depuis son téléphone, et être prévenu avant d'être à sec.**

En Guadeloupe, beaucoup de maisons vivent au rythme des coupures d'eau et des tours d'eau. On installe une cuve tampon et un surpresseur pour tenir entre deux arrivées d'eau, mais même ça ce n'est pas toujours suffisant et on ne sait pas toujours facilement ce qu'il reste dedans à moins d'aller voir dans la cuve, jusqu'au moment où le robinet crache de l'air et où la pompe risque de se désamorcer.

Nidlo est un petit projet domotique composé d'un boîtier à poser au-dessus de la cuve. Il mesure le niveau d'eau de la cuve en continu via un capteur à ultrason, l'affiche sur une page web accessible uniquement depuis le réseau wifi de la maison et peut également envoyer un message Telegram à toute la famille quand la cuve baisse trop.

---

## Ce que ça fait

- **Mesure le niveau de la cuve** toutes les ~300 ms avec un capteur à ultrasons étanche
- **Donne le niveau en litres utiles**
- **Envoie des alertes Telegram** à des paliers clairs :
  - **niveau bas** (50 % par défaut) : il faut commencer à économiser ;
  - **palier critique** (30 %) : il en reste vraiment peu ;
  - **à sec** : la pompe va se désamorcer, coupez le robinet de la cuve ;
  - **rétablissement** : l'eau est revenue (60 %), l'épisode est terminé.

  Chaque alerte part **une seule fois** par épisode. Un niveau qui oscille autour d'un seuil ne déclenche pas une avalanche de messages.
- **Répond à `/niveau`** sur Telegram, pour toute personne que vous avez autorisée.
- **Peut publier les alertes dans un groupe Telegram** (la famille, les voisins, la coloc…) sans donner à ce groupe le droit de commander le boîtier.
- **Garde 8 jours d'historique** (un relevé toutes les 15 min), affichés en graphique sur la page web et téléchargeables en CSV.
- **Se met à jour par WiFi** une fois installé (OTA) : plus besoin d'aller voir la cuve avec un câble USB pour mettre à jour.
- **Redémarre tout seul** en cas de souci (WiFi perdu plus de 15 min, capteur muet plus de 10 min, blocage du programme).

## Comment ça marche

```
   ┌──────────────┐  ultrasons   ┌────────────────────┐   WiFi de la maison
   │  Capteur     │ ───────────▶ │  ESP32             │ ─────────┬──────────────────────┐
   │  A02YYUW     │    (UART)    │  - filtre          │          │                      │
   │  (au-dessus  │              │  - calcul litres   │          ▼                      ▼
   │   de la cuve)│              │  - alertes         │   Page web locale         Telegram
   └──────────────┘              │  - historique 8 j  │   http://nidlo.local        (alertes,
                                 └────────────────────┘   graphe, API JSON          /niveau)
```

- **Un seul boîtier**, alimenté sur secteur, posé au-dessus de la cuve.
- **Aucun serveur ni abonnement** : l'ESP32 parle directement à l'API Telegram. Il suffit d'un WiFi qui atteint la cuve (un répéteur fait l'affaire).
- **Tout se règle à distance** : seuils, calibration, Telegram et réseau se changent par des commandes, envoyées depuis la page web ou par le port série. Les réglages sont gardés en mémoire et survivent aux coupures de courant.
- **En cas de doute, il se tait plutôt que de mentir** : si le capteur ne répond plus ou si la calibration est incohérente, aucune alerte « plus d'eau » n'est envoyée sur une mesure fausse. Le propriétaire est prévenu du problème.

## Matériel

| Pièce | Remarque | Utilisé ici |
|---|---|---|
| Carte ESP32 DevKit (type `esp32dev`, 38 broches) | n'importe quel clone courant | [Amazon](https://www.amazon.fr/dp/B0D8T7LZF2) |
| Capteur ultrason **A02YYUW**, version **UART** | étanche IP67, supporte bien l'humidité d'une cave. Éviter le JSN-SR04T, que la condensation fausse | [AliExpress](https://fr.aliexpress.com/item/4000312560051.html) |
| Alimentation 5 V (chargeur USB) | le boîtier reste branché sur secteur | |
| Boîtier étanche, câble, presse-étoupe | | |

Budget indicatif : 25 à 40 € de pièces.

### Câblage

| Capteur A02YYUW | ESP32 |
|---|---|
| VCC | 3V3 (le capteur accepte 3,3 à 5 V ; alimenté en 3,3 V, son signal reste compatible avec l'ESP32) |
| GND | GND |
| TX | GPIO 16 (RX2) |
| RX | **non branché** : le capteur envoie alors ses mesures en continu |

### Pose

Fixez le capteur **au-dessus de la cuve, face vers le bas**, à la verticale de l'eau, loin des parois et de l'arrivée d'eau. Le capteur ne voit rien à moins de 3 cm : laissez au moins cette marge au-dessus du niveau d'eau le plus haut.

> **Limites actuelles**
> - Le calcul des litres suppose une **cuve cylindrique couchée**. Les cuves verticales et les cuves cubiques (IBC) ne sont pas encore prises en charge.
> - L'heure est réglée sur le fuseau des Antilles (UTC-4, sans heure d'été), dans `firmware/include/heure_locale.h`.
>
> Les contributions sont les bienvenues !

## Installation

### 1. Récupérer le code et l'outil de compilation

```bash
git clone https://github.com/thibon/nidlo.git
cd nidlo
```

Installez [VS Code](https://code.visualstudio.com/) puis l'extension **PlatformIO IDE**. Ouvrez le dossier `firmware/`.

### 2. Renseigner votre configuration

```bash
cp firmware/include/secrets.h.exemple firmware/include/secrets.h
```

Dans `secrets.h`, renseignez au minimum :

- `FALLBACK_WIFI_SSID` et `FALLBACK_WIFI_PASSWORD` : votre WiFi ;
- `CUVE_DIAMETRE_MM` : le diamètre intérieur de la cuve ;
- `CUVE_D_AXE_MM` : la distance entre la face du capteur et l'axe (le centre) de la cuve ;
- `FALLBACK_VOLUME_L` : la capacité de la cuve indiquée par le fabricant.

`secrets.h` n'est jamais envoyé sur Git. Ces valeurs servent seulement au premier démarrage : ensuite, tout se règle par commande (voir plus bas).

### 3. Premier flash, par USB

Branchez l'ESP32 à l'ordinateur, puis :

```bash
cd firmware
pio run -e esp32dev -t upload
pio device monitor        # tapez ? pour l'aide
```

### 4. Mises à jour suivantes, par WiFi

Une fois la carte installée à la cuve :

```bash
pio run -e esp32dev-ota -t upload
```

## Calibration

Le boîtier doit connaître deux repères :

- **le repère plein** : la surface de l'eau quand la cuve est au plus haut en temps normal ;
- **le repère vide** : la surface en dessous de laquelle la pompe aspire de l'air.

Le plus simple est de taper `plein` quand la cuve est pleine et `vide` quand elle atteint le repère vide : la mesure du moment est enregistrée. Vous pouvez aussi entrer les distances directement avec `dpleine <mm>` et `dvide <mm>`.

La commande `etat` affiche le niveau, la calibration et son éventuelle incohérence.

## Telegram

1. Sur Telegram, écrivez à **@BotFather**, tapez `/newbot` et notez le **jeton** qu'il vous donne.
2. Envoyez un message à votre nouveau bot, puis ouvrez `https://api.telegram.org/bot<jeton>/getUpdates` dans un navigateur et relevez votre **chat_id**.
3. Sur le boîtier :
   ```
   telegramtoken <jeton>
   telegramchat <chat_id>
   ```

Vous êtes alors le **propriétaire** : vous recevez les alertes et les avis techniques (redémarrages, calibration…).

**Autoriser d'autres personnes** : quand un inconnu écrit au bot, il ne reçoit aucune réponse, et vous recevez un message avec son identifiant. Répondez `/allow <id>` pour l'autoriser. Il pourra alors demander `/niveau` et recevra les alertes de niveau.

**Publier dans un groupe** : ajoutez le bot au groupe, puis réglez `telegramcanal <chat_id du groupe>` (et `telegramcanalthread <n>` pour un sujet précis). Les alertes y sont publiées, mais personne ne peut commander le boîtier depuis le groupe.

## Page web et commandes

Sur le WiFi de la maison :

| Adresse | Contenu |
|---|---|
| `http://nidlo.local/` | niveau actuel et état du boîtier |
| `/graphe` | courbe des 8 derniers jours |
| `/serie.csv` | ces mêmes relevés, à ouvrir dans un tableur |
| `/api` | tout l'état en JSON, pour Home Assistant ou un script |
| `/journal` | journal technique (démarrages, redémarrages, anomalies) |
| `/commande` | formulaire pour envoyer une commande |

Les commandes s'envoient depuis `/commande`, par le port série, ou en ligne de commande :

```bash
curl -d "commande=etat" http://nidlo.local/cli
```

| Commande | Effet |
|---|---|
| `?` | aide complète |
| `etat` | niveau, calibration, seuils, mémoire |
| `plein` / `vide` | enregistre la mesure actuelle comme repère plein / vide |
| `seuilbas <%>` | seuil de l'alerte de niveau bas (50 par défaut) |
| `seuilcrit <%>` | palier critique, sous le seuil bas (30 par défaut) |
| `seuilretabli <%>` | niveau qui clôt l'épisode, au-dessus du seuil bas (60 par défaut) |
| `rappelalerte <h>` | rappel si l'épisode dure (0 = pas de rappel) |
| `telegramautoriser <id>` / `telegramretirer <id>` | gérer les personnes autorisées |
| `ssid`, `motdepasse`, `nom`, `ip <a.b.c.d\|auto>` | réseau (appliqué au redémarrage) |
| `raz` | efface la calibration |
| `oublier` | efface la configuration réseau |
| `reboot` | redémarre le boîtier |

## Sécurité : à lire

Ce projet est 100% le produit d'un développement agentique. Le code n'a pas été relu, des failles de sécurité peuvent exister. Si vous en remarquez, signalez les via l'onglet [Security](https://github.com/thibon/nidlo/security).

La page web et `/cli` **n'ont pas de mot de passe**. Le boîtier part du principe que le WiFi de la maison est un réseau de confiance. **N'exposez jamais le boîtier sur internet** (pas de redirection de port sur la box). Telegram est le seul canal ouvert vers l'extérieur, et il ne répond qu'aux personnes autorisées.

`/cli` n'exécute que les commandes adressées au boîtier par son nom (`http://nidlo.local`) ou par son adresse IP. Une page d'un autre site, ouverte sur un ordinateur de la maison, ne peut donc pas le commander à votre insu.

**La mise à jour par WiFi n'a pas de mot de passe par défaut** : toute personne connectée au WiFi de la maison peut installer un autre programme sur le boîtier. Pour l'empêcher, définissez un mot de passe avec la commande `ota <mot de passe>` (ou `FALLBACK_OTA_PASSWORD` dans `secrets.h`), redémarrez le boîtier, puis ajoutez-le à chaque mise à jour :

```bash
pio run -e esp32dev-ota -t upload --upload-flags="--auth=<mot de passe>"
```

## Développement

Le cœur du programme (calcul du niveau, alertes, bot Telegram, historique, réglages) n'a aucune dépendance Arduino. Il est testé sur ordinateur, sans carte :

```bash
firmware/test_native/lancer.sh
```

Il suffit d'un compilateur C++17 (`g++` ou `clang++`). Sur macOS, si les en-têtes standard sont introuvables :

```bash
CXXFLAGS="-isystem $(xcrun --show-sdk-path)/usr/include/c++/v1" firmware/test_native/lancer.sh
```

## Pistes pour la suite

- Prendre en charge les cuves verticales et cubiques (IBC).
- Compter l'eau qui arrive du réseau avec un débitmètre, pour tenir un journal des coupures (dates, durées) à opposer au fournisseur.
- Annoncer la prochaine arrivée d'eau d'après les plannings de tours d'eau publiés par les communes (et voir si les tours d'eau affichés sont appliqués. Spoiler: pas de partout)

## Contribuer, poser une question

- **Un bug, une idée d'amélioration** : ouvrez une [issue](https://github.com/thibon/nidlo/issues).
- **Une question, un retour d'installation, une photo de votre montage** : passez par les [discussions](https://github.com/thibon/nidlo/discussions).
- **Une faille de sécurité** : signalez-la en privé avec le bouton *Report a vulnerability* de l'onglet [Security](https://github.com/thibon/nidlo/security), pas dans une issue publique.

## Support

Nidlo est un projet open source, développé et maintenu sur du temps libre, pour un besoin initialement personnel. Le support est assuré **au mieux** (*best effort*) : les issues et les discussions sont lues et traitées dès que possible, mais sans délai de réponse ni garantie de correction. Comme le précise la licence, le logiciel est fourni « tel quel », sans garantie d'aucune sorte.

## Usage commercial

Le projet est open source : vous êtes libre de le reprendre, de l'adapter, de le réutiliser et de le revendre, seul ou intégré à vos propres prestations, dans le respect de la [licence MIT](LICENSE).

Je ne propose **aucun service aux particuliers** : ni vente de boîtiers, ni installation, ni assistance individuelle en dehors des issues et des discussions.

En revanche, je suis ouvert aux **échanges avec les professionnels** : plombiers, électriciens, installateurs, conciergeries, gestionnaires de locations, syndics… Si vous voulez proposer Nidlo à vos clients et en discuter, écrivez à **[projet-monitoring-cuve@outlook.fr](mailto:projet-monitoring-cuve@outlook.fr)**.

## Licence

Distribué sous [licence MIT](LICENSE) : vous pouvez utiliser, modifier et redistribuer ce code librement, y compris dans un projet commercial, à condition de conserver la mention de copyright et le texte de la licence.
