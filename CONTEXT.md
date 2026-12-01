# Niveau de cuve et alertes

Un boîtier posé au-dessus de la cuve tampon d'une maison, qui mesure en continu l'eau qu'il reste et prévient la maison sur Telegram avant que la cuve soit à sec. Pensé pour la Guadeloupe, où les coupures d'eau et les tours d'eau obligent beaucoup de foyers à vivre sur une cuve.

Ce fichier fixe le vocabulaire employé dans le code, les ADR et les messages.

## Langage

### La cuve

**Cuve tampon**:
Réservoir intercalé entre le réseau de ville et la pompe de surpression, qui sert de réserve pour tous les usages de la maison quand le réseau ne livre plus.
_Avoid_: réservoir, citerne

**Capacité nominale**:
Le volume total de la cuve tampon pleine jusqu'en haut, tel que donné par le fabricant ; une donnée physique de la cuve, distincte de ce qu'on peut réellement y puiser.
_Avoid_: volume total, contenance

**Repère plein**:
La surface d'eau la plus haute que la cuve tampon atteint en service ; la cuve n'est jamais remplie jusqu'en haut, il reste toujours de l'air au-dessus.
_Avoid_: haut de cuve, niveau max

**Repère vide**:
La surface d'eau en dessous de laquelle la pompe de surpression aspire de l'air et se désamorce ; l'eau restant sous ce repère, au fond de la cuve tampon, ne compte pas.
_Avoid_: fond de cuve, niveau min

**Volume utile**:
L'eau que la cuve tampon contient entre son repère vide et son repère plein ; c'est la seule eau qui compte pour la maison, toujours inférieure à la capacité nominale.
_Avoid_: volume disponible, volume total

**Niveau de cuve**:
La part du volume utile actuellement présente dans la cuve tampon, exprimée en pourcentage — jamais une fraction de la hauteur d'eau, qui sur une cuve couchée ne dit pas combien de litres il reste.
_Avoid_: hauteur, remplissage

**Série du niveau**:
Les relevés du niveau de cuve des huit derniers jours, un toutes les quinze minutes, conservés pour voir comment la cuve tampon se vide et se remplit ; un trou dans la série veut dire qu'on n'a pas mesuré, jamais que la cuve n'a pas bougé.
_Avoid_: historique, courbe

### Le boîtier

**Boîtier**:
L'ESP32 alimenté sur secteur et son capteur ultrason, posés au-dessus de la cuve tampon ; il mesure, décide des alertes et les envoie lui-même, sans serveur.
_Avoid_: module, capteur (pour parler de l'ensemble)

**Propriétaire**:
Le chat Telegram qui reçoit toutes les alertes et tous les avis techniques du boîtier, et le seul à pouvoir en autoriser d'autres.
_Avoid_: admin, administrateur

**Chat autorisé**:
Un chat Telegram que le propriétaire a autorisé à interroger le bot ; il reçoit la réponse à ses questions et les alertes de niveau, mais pas les avis techniques réservés au propriétaire.
_Avoid_: utilisateur, abonné

**Groupe de publication**:
Un groupe Telegram (et éventuellement un sujet de ce groupe) où les alertes de niveau sont publiées ; une destination, jamais une autorisation : on n'y commande rien.
_Avoid_: canal admin, groupe autorisé

### Les alertes

**Alerte de niveau**:
Message envoyé au propriétaire et aux chats autorisés (ou au groupe de publication) quand le niveau de cuve appelle un geste que n'importe qui à la maison peut faire : niveau bas, palier critique, palier à sec, et l'annonce de rétablissement qui clôt l'épisode bas. Chaque alerte part une fois à l'entrée dans son palier, puis se tait jusqu'à son réarmement.
_Avoid_: alarme, notification de niveau

**Palier critique**:
L'alerte de niveau envoyée quand la cuve tampon descend sous un seuil critique placé sous le seuil bas ; elle parle même quand l'alerte de niveau bas de l'épisode est déjà partie, pour dire « plus bas qu'avant » là où l'alerte basse s'est tue.
_Avoid_: alerte très basse, seuil d'urgence

**Épisode bas**:
La période qui s'ouvre à la première alerte de niveau bas, critique ou à sec, et que seule l'annonce de rétablissement clôt ; une cuve trouvée haute sans épisode ouvert n'a rien à rétablir.
_Avoid_: incident, période basse

**Palier à sec**:
L'alerte de niveau envoyée quand la cuve tampon atteint son repère vide : il n'y a plus d'eau utile et la pompe de surpression va se désamorcer, il faut couper le robinet de la cuve.
_Avoid_: alerte vide, niveau zéro

**Réarmement**:
Le niveau auquel une alerte de niveau redevient active : le bord opposé de la bande morte — le seuil de rétablissement pour l'alerte de niveau bas, et inversement — jamais le seuil qui vient de sonner, sans quoi un niveau qui oscille autour de ce seuil redéclenche à chaque passage.
_Avoid_: reset, remise à zéro

**Mesure non fiable**:
Une mesure dont le boîtier n'est pas sûr : capteur muet, ou calibration incohérente avec la géométrie de la cuve. Elle ne déclenche jamais d'alerte de niveau ; le propriétaire est prévenu du problème lui-même.
_Avoid_: erreur capteur, 0 %
