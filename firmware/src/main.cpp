// Nidlo — niveau de cuve tampon et alertes Telegram
//
// Lit la sonde ultrason A02YYUW (UART) posée au-dessus de la cuve tampon,
// filtre et calibre la mesure, l'expose en WiFi (page web + /api JSON) et
// au clavier série, et envoie les alertes de niveau sur Telegram.

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include <LittleFS.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <esp_task_wdt.h>
#include <StreamString.h>
#include <time.h>
#include <algorithm>

#include "secrets.h"
#include "acces_cli.h"
#include "bot_telegram.h"
#include "serie_niveau.h"
#include "niveau_cuve.h"
#include "alertes_niveau.h"
#include "fichiers_littlefs.h"
#include "heure_locale.h"
#include "reglages.h"
#include "stockage_preferences.h"

// A incrementer a chaque flash (USB ou OTA) : seul moyen simple de
// confirmer visuellement (etat/api/page web) qu'une mise a jour a
// reellement pris effet sur la carte, plutot que de deviner a l'absence
// d'erreur.
constexpr const char* FIRMWARE_VERSION = "1.0.0";

// ---------------------------------------------------------------------
// Journal technique (LittleFS) : les evenements autonomes (demarrage,
// redemarrages de securite) qui n'atteignaient jusqu'ici que le port
// serie, donc invisibles une fois la carte installee a la cuve.
// ---------------------------------------------------------------------
constexpr const char* JOURNAL_CHEMIN = "/journal.log";
constexpr size_t JOURNAL_TAILLE_MAX = 4096; // au-dela, on repart de zero plutot qu'une vraie rotation

// Epoch seulement si NTP a donne une heure plausible (2020 ou apres), 0
// sinon : chaque appelant (journal, delais d'avis, serie du niveau, rappel
// des alertes, graphe) s'abstient plutot que de juger sur une base fausse.
uint32_t epochCourante() {
  time_t maintenant = time(nullptr);
  return maintenant < 1577836800 ? 0 : (uint32_t)maintenant; // 2020-01-01 UTC
}

String horodatage() {
  time_t maintenant = epochCourante();
  if (maintenant == 0) return "+" + String(millis() / 1000) + "s"; // pas encore synchronise (ex: tout debut du boot)
  struct tm local;
  localtime_r(&maintenant, &local);
  char buf[20];
  strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &local);
  return String(buf);
}

void journaliserNiveau(const char* niveau, const String& message) {
  File verif = LittleFS.open(JOURNAL_CHEMIN, "r");
  if (verif) {
    bool tropGros = verif.size() > JOURNAL_TAILLE_MAX;
    verif.close();
    if (tropGros) LittleFS.remove(JOURNAL_CHEMIN);
  }
  File f = LittleFS.open(JOURNAL_CHEMIN, "a");
  if (!f) return; // LittleFS non monte ou erreur : le message reste au moins visible sur Serial
  f.println("[" + horodatage() + "] [" + niveau + "] " + message);
  f.close();
}

void journaliser(const String& message) {
  journaliserNiveau("INFO", message);
}

// ---------------------------------------------------------------------
// Sonde A02YYUW (UART, cadence libre ~300ms, RX du capteur laissé flottant)
// ---------------------------------------------------------------------
constexpr uint8_t PIN_RX_SONDE = 16;  // ESP32 RX2 <- TX du capteur
constexpr uint8_t PIN_TX_SONDE = 17;  // non câblé côté capteur
HardwareSerial SerieSonde(2);

constexpr uint16_t SONDE_BAUD = 9600;
constexpr uint16_t SONDE_DISTANCE_MIN_MM = 30;    // zone morte constructeur (~3 cm)
constexpr uint16_t SONDE_DISTANCE_MAX_MM = 4500;  // portée max constructeur
constexpr uint32_t SONDE_TIMEOUT_MUET_MS = 5000;       // capteur "muet" au-delà
constexpr uint32_t SONDE_MUET_REDEMARRAGE_MS = 10UL * 60 * 1000; // redémarrage si muet >10 min

// Médiane glissante sur les 9 dernières mesures valides
constexpr uint8_t TAILLE_FENETRE_MEDIANE = 9;
uint16_t fenetreMesures[TAILLE_FENETRE_MEDIANE] = {0};
uint8_t nbMesuresRecues = 0;   // jusqu'à TAILLE_FENETRE_MEDIANE
uint8_t indexFenetre = 0;

uint16_t derniereDistanceBrute = 0;
uint16_t derniereMedianeMm = 0;
uint16_t derniereDispersionMm = 0;
uint32_t derniereMesureValideMs = 0;
bool capteurMuet = true;

// ---------------------------------------------------------------------
// Calibration (persistée en NVS). Les valeurs simples sont des reglages de
// la table (voir "Reglages" plus bas) : NVS prime des qu'elles ont ete
// reglees une fois, repli sur secrets.h sinon, et "raz" y revient.
// ---------------------------------------------------------------------
Preferences prefs;

float dPleineMm, dVideMm, capaciteNominaleL;

// Consignes des alertes de niveau (alertes_niveau.h) : stockees ici, mais
// interpretees par le module seul.
ConsignesNiveau consignesNiveau;

bool calibrationCoherente(); // definie plus bas (Conversion distance -> niveau de cuve)

// Calibration telle qu'elle est en NVS, partagee par la page, /api et `etat`.
// Une calibration incoherente avec la cuve rend la mesure non fiable :
// le dire ici evite de chercher la panne du cote du capteur.
String texteCalibration() {
  String t = "d_pleine " + String(dPleineMm, 0) + " mm, d_vide " + String(dVideMm, 0) + " mm";
  if (capaciteNominaleL <= 0) {
    return t + " (incohérente : capacité nominale nulle, à régler avec \"volume\" ; "
               "mesure ignorée, aucune alerte de niveau)";
  }
  if (!calibrationCoherente()) {
    return t + " (incohérente : il faut d_pleine < d_vide, entre " +
           String(CUVE_D_AXE_MM - CUVE_DIAMETRE_MM / 2, 0) + " et " +
           String(CUVE_D_AXE_MM + CUVE_DIAMETRE_MM / 2, 0) +
           " mm ; mesure ignorée, aucune alerte de niveau)";
  }
  return t + " (course " + String(dVideMm - dPleineMm, 0) + " mm)";
}

// ---------------------------------------------------------------------
// Réseau (NVS avec repli sur secrets.h — voir secrets.h.exemple)
// ---------------------------------------------------------------------
std::string ssidCourant, motDePasseCourant, otaMotDePasseCourant, hostnameCourant;
bool dhcpCourant;
String ipCourante;
std::string passerelleCourante, masqueCourant;

// "ip <adresse|auto>" bascule aussi le DHCP : hors de la table.
void chargerAdresseIp() {
  dhcpCourant = prefs.getBool("usedhcp", !FALLBACK_USE_STATIC_IP);
  ipCourante  = prefs.getString("ip", FALLBACK_STATIC_IP);
}

// ---------------------------------------------------------------------
// Telegram (NVS avec repli sur secrets.h, meme regle que le reste --
// ticket #12). Helper generique : n'importe quel appelant lui donne un
// message, il ne sait rien de qui l'a declenche ni pourquoi.
//
// Ticket #16 : telegramChatId reste l'IDENTITE du proprietaire, et la
// destination par defaut de ce que la carte emet d'elle-meme.
// telegramChatsAutorises ouvre /niveau a d'autres chats (famille,
// voisins) sans elargir la surface de commande, et un expediteur non
// autorise continue de ne recevoir aucune reponse. Seule exception cote
// destination : les alertes de niveau de cuve partent aussi a ces chats
// (envoyerTelegramATous()). Un sujet du
// groupe Telegram peut remplacer ces destinataires pour les alertes
// d'eau (telegramCanalChatId + telegramCanalThreadId) : c'est une
// destination de publication, jamais une autorisation, et les commandes y
// restent ignorees. Le proprietaire est autorise quoi qu'il arrive, meme si
// la liste est vide ou abimee (voir bot_telegram.h).
// ---------------------------------------------------------------------
std::string telegramBotToken, telegramChatId;
std::string telegramCanalChatId, telegramCanalThreadId; // sujet « eau », vide = destinataires habituels
std::string telegramChatsAutorises;     // "id1,id2", vide = personne d'autre
bool telegramNotifierInconnus = true;   // aviser le proprietaire d'une tentative ignoree

// La liste se tient par telegramautoriser / telegramretirer / /allow : hors
// de la table.
void chargerChatsAutorises() {
  telegramChatsAutorises = prefs.getString("tgautres", FALLBACK_TELEGRAM_CHATS_AUTORISES).c_str();
}

// Seul point d'ecriture de la liste, que le changement vienne de la console
// ou de /allow.
void persisterChatsAutorises() {
  prefs.putString("tgautres", telegramChatsAutorises.c_str());
}

// ---------------------------------------------------------------------
// Reglages simples (reglages.h) : chaque reglage qui ne fait qu'enregistrer
// une valeur est decrit ici, une fois. Le module en tire le chargement au
// demarrage, la commande et sa reponse, "raz"/"oublier" et l'aide. Les cles
// NVS et leurs types sont ceux d'avant la table : une carte deja installee
// retrouve ses reglages.
// ---------------------------------------------------------------------
// Ce que le module applique reellement, partage par l'etat et les reponses
// des commandes de reglage -- jamais la consigne brute seule.
std::string reponseAlertesNiveau() {
  return "Alertes niveau : " + decrireAlertesNiveau(consignesNiveau).resume;
}

StockagePreferences stockagePrefs(prefs);

Reglages reglages(stockagePrefs, {
  // Calibration : effacee par "raz".
  Reglage::nombre("dpleine", "dpleine", &dPleineMm, FALLBACK_D_PLEINE_MM, "mm", "d_pleine")
      .dansGroupe(GroupeReglage::Calibration),
  Reglage::nombre("dvide", "dvide", &dVideMm, FALLBACK_D_VIDE_MM, "mm", "d_vide")
      .dansGroupe(GroupeReglage::Calibration),
  Reglage::nombre("volume", "vol", &capaciteNominaleL, FALLBACK_VOLUME_L, "L", "capacité nominale")
      .dansGroupe(GroupeReglage::Calibration),

  // Alertes de niveau : la reponse est ce que le module applique reellement
  // apres le changement, y compris quand c'est le seuil bas qui, en bougeant,
  // rend le palier critique ou le retablissement inexploitable.
  Reglage::nombre("seuilbas", "seuilbas", &consignesNiveau.seuil_bas_pct, FALLBACK_SEUIL_NIVEAU_BAS_PCT, "%",
                  "seuil bas").avecReponse(reponseAlertesNiveau),
  Reglage::nombre("seuilretabli", "seuilretabli", &consignesNiveau.seuil_retablissement_pct,
                  FALLBACK_SEUIL_RETABLISSEMENT_PCT, "%", "seuil de rétablissement")
      .avecReponse(reponseAlertesNiveau),
  Reglage::nombre("seuilcrit", "seuilcrit", &consignesNiveau.seuil_critique_pct, FALLBACK_SEUIL_CRITIQUE_PCT,
                  "%", "palier critique").avecReponse(reponseAlertesNiveau),
  Reglage::entier("rappelalerte", "rappelmax", &consignesNiveau.rappel_max_s,
                  (uint32_t)FALLBACK_RAPPEL_MAX_H * 3600, "h", "rappel maximal", 3600)
      .avecReponse(reponseAlertesNiveau),

  // Telegram.
  Reglage::texte("telegramtoken", "tgtoken", &telegramBotToken, FALLBACK_TELEGRAM_BOT_TOKEN, "jeton Telegram")
      .secret(),
  Reglage::texte("telegramchat", "tgchat", &telegramChatId, FALLBACK_TELEGRAM_CHAT_ID,
                 "chat Telegram du propriétaire"),
  // Publication des alertes d'eau dans un groupe Telegram.
  // Deux reglages separes parce que la commande simple de la table ne prend
  // qu'un argument ; "raz"/"oublier" ne les effacent pas (ce ne sont ni une
  // calibration ni un reglage reseau).
  Reglage::texte("telegramcanal", "tgcanal", &telegramCanalChatId, FALLBACK_TELEGRAM_CANAL_CHAT_ID,
                 "chat de publication des alertes d'eau")
      .avecNote("groupe Telegram ; vide = propriétaire et chats autorisés"),
  Reglage::texte("telegramcanalthread", "tgcanalthread", &telegramCanalThreadId,
                 FALLBACK_TELEGRAM_CANAL_THREAD_ID, "sujet (topic) de publication")
      .avecNote("numéro du sujet « eau » ; vide = sujet General"),
  Reglage::booleen("telegramnotifinconnus", "tgnotif", &telegramNotifierInconnus,
                   FALLBACK_TELEGRAM_NOTIFIER_INCONNUS, "avis des tentatives ignorées")
      .avecNote("un par chat et par 6 h au plus ; le journal les garde toutes"),

  // Reseau : efface par "oublier". Jamais applique a chaud.
  Reglage::texte("ssid", "ssid", &ssidCourant, FALLBACK_WIFI_SSID, "SSID")
      .dansGroupe(GroupeReglage::Reseau).avecNote("reconnecter ou reboot pour appliquer"),
  Reglage::texte("motdepasse", "pass", &motDePasseCourant, FALLBACK_WIFI_PASSWORD, "mot de passe WiFi")
      .dansGroupe(GroupeReglage::Reseau).secret().avecNote("reconnecter ou reboot pour appliquer"),
  // Purement optionnel : seul ArduinoOTA s'en sert.
  Reglage::texte("ota", "ota", &otaMotDePasseCourant, FALLBACK_OTA_PASSWORD, "mot de passe OTA")
      .dansGroupe(GroupeReglage::Reseau).secret().avecNote("reboot pour appliquer"),
  Reglage::texte("nom", "nom", &hostnameCourant, FALLBACK_HOSTNAME, "hostname")
      .dansGroupe(GroupeReglage::Reseau).avecNote("reboot pour appliquer"),
  Reglage::adresse("passerelle", "gw", &passerelleCourante, FALLBACK_GATEWAY, "passerelle")
      .dansGroupe(GroupeReglage::Reseau).avecNote("reboot pour appliquer"),
  Reglage::adresse("masque", "mask", &masqueCourant, FALLBACK_SUBNET, "masque")
      .dansGroupe(GroupeReglage::Reseau).avecNote("reboot pour appliquer"),
});

// Ne bloque ni ne retarde l'evenement signale : un echec (pas de WiFi,
// Telegram injoignable) ne fait qu'annuler l'envoi, jamais le journal ou
// le redemarrage qui l'accompagnent -- voir les points d'appel. Note
// honnete : la notification "WiFi perdu" est justement celle qui a le
// moins de chances d'arriver, puisque le WiFi est par definition coupe au
// moment ou on tente de l'envoyer. Rien a y faire sans canal independant
// du WiFi (GSM, etc.), hors de portee de ce ticket.
bool envoyerTelegramA(const String& destinataire, const String& message, const String& fil = "") {
  if (telegramBotToken.length() == 0 || destinataire.length() == 0) return false;
  if (WiFi.status() != WL_CONNECTED) return false;

  WiFiClientSecure client;
  client.setInsecure(); // pas de validation de certificat : usage courant pour un bot sur microcontroleur
  HTTPClient http;
  http.setTimeout(5000);
  if (!http.begin(client, String("https://api.telegram.org/bot") + telegramBotToken.c_str() + "/sendMessage")) return false;
  http.addHeader("Content-Type", "application/json");
  JsonDocument doc;
  doc["chat_id"] = destinataire;
  doc["text"] = message;
  // Sujet (topic) d'un groupe forum : sans ce champ, le message part dans le
  // sujet General. Un fil vide n'est pas ecrit du tout, sinon Telegram
  // refuserait l'envoi vers une conversation privee.
  if (fil.length()) doc["message_thread_id"] = fil.toInt();
  String corps;
  serializeJson(doc, corps);
  int code = http.POST(corps);
  http.end();
  return code == 200;
}

// Envoi au proprietaire (le cas courant : alertes, redemarrages, avis).
// La variante adressee existe parce qu'une question posee par un chat
// autorise doit recevoir SA reponse -- sinon un proche interroge le bot
// et c'est le proprietaire qui lit la reponse (ticket #16).
bool envoyerTelegram(const String& message) {
  return envoyerTelegramA(String(telegramChatId.c_str()), message);
}

// Alertes de niveau de cuve : au proprietaire ET aux chats autorises
// -- n'importe qui a la maison peut
// couper le robinet de la cuve. Tout le reste reste au proprietaire seul.
// Un envoi peut prendre jusqu'a 5 s : le chien de garde est nourri entre
// deux, sans quoi six destinataires suffiraient a le declencher.
void envoyerTelegramATous(const String& message) {
  for (const std::string& chat : destinatairesAlertes(ChatsTelegram{telegramChatId, telegramChatsAutorises})) {
    esp_task_wdt_reset();
    envoyerTelegramA(String(chat.c_str()), message);
  }
}

// Alertes d'eau : le sujet du groupe Telegram quand il est
// configure, sinon les destinataires historiques. Un echec d'envoi dans le
// sujet retombe sur ces destinataires : une alerte ne doit jamais se perdre
// parce que le bot a ete retire du groupe ou que le sujet a ete supprime.
void envoyerAlerteEau(const String& message) {
  if (telegramCanalChatId.empty()) {
    envoyerTelegramATous(message);
    return;
  }
  esp_task_wdt_reset();
  if (envoyerTelegramA(String(telegramCanalChatId.c_str()), message, String(telegramCanalThreadId.c_str()))) return;
  envoyerTelegramATous(message);
}

// ---------------------------------------------------------------------
// Reception Telegram (ticket #14, autorisations elargies au #16) :
// interroge getUpdates periodiquement, jamais en long-polling (bloquerait
// la boucle principale et affamerait le chien de garde/le reste du
// systeme). Seul le proprietaire et les chats explicitement autorises sont
// servis ; tout autre expediteur est ignore -- pas juste "non
// authentifie" : Telegram est un canal expose a internet, pas le LAN de
// confiance. Ce qui est repondu, a qui, et ce que le
// proprietaire apprend d'un inconnu est decide par bot_telegram.h ; ici,
// seulement le transport (HTTP, JSON, offset) et l'execution des actions.
// ---------------------------------------------------------------------
constexpr uint32_t TELEGRAM_POLL_INTERVAL_MS = 5000;

// Definies plus bas (section Conversion distance -> niveau de cuve) ;
// declarees ici pour etre visibles depuis verifierCommandesTelegram()
// ci-dessous (meme motif que le "void gererCli();" plus loin dans ce fichier).
float niveauPourcent();
String texteNiveau();

long telegramOffset = 0;
AvisInconnus avisInconnus; // en RAM : un redemarrage re-signale au plus une fois chaque inconnu
bool telegramOffsetInitialise = false; // premier appel : n'avance l'offset sur aucun ancien
                                        // message trainant, ne traite qu'a partir du suivant

void verifierCommandesTelegram() {
  if (telegramBotToken.length() == 0 || telegramChatId.length() == 0) return;
  if (WiFi.status() != WL_CONNECTED) return;

  static uint32_t derniereVerifMs = 0;
  if (millis() - derniereVerifMs < TELEGRAM_POLL_INTERVAL_MS) return;
  derniereVerifMs = millis();

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(5000);
  String url = String("https://api.telegram.org/bot") + telegramBotToken.c_str() +
               "/getUpdates?timeout=0&offset=" + String(telegramOffset);
  if (!http.begin(client, url)) return;
  int code = http.GET();
  if (code != 200) { http.end(); return; }
  String reponse = http.getString();
  http.end();

  JsonDocument doc; // ArduinoJson 7 : taille geree dynamiquement, pas de capacite a deviner
  if (deserializeJson(doc, reponse) != DeserializationError::Ok) return;

  for (JsonObject maj : doc["result"].as<JsonArray>()) {
    long updateId = maj["update_id"] | 0L;
    telegramOffset = updateId + 1; // accuse reception aupres de Telegram, traite ou non ci-dessous

    if (!telegramOffsetInitialise) continue; // backlog d'avant ce premier appel : ignore sans reponse

    // long (32 bits sur ESP32) etait trop etroit : un id Telegram recent, et
    // n'importe quel groupe/supergroupe (forme -100xxxxxxxxxx), depasse
    // systematiquement 2^31. Avec | 0L, ArduinoJson (getter type-safe) rendait
    // alors 0 au lieu de tronquer -- silencieusement, jusqu'a l'avis "chat 0"
    // qui a revele le bug : l'id reel n'etait deja plus recuperable a ce
    // stade. long long (64 bits) evite l'ecueil ; snprintf plutot que
    // String(long long), dont la disponibilite sur ce coeur n'est pas a parier.
    long long chatIdLL = maj["message"]["chat"]["id"] | 0LL;
    char chatIdBuf[24];
    snprintf(chatIdBuf, sizeof(chatIdBuf), "%lld", chatIdLL);
    // Pour un groupe, le titre du chat porte le contexte : l'expediteur seul
    // ne dit pas d'ou vient le message.
    std::string expediteur = maj["message"]["from"]["first_name"] | "";
    if (expediteur.empty()) expediteur = maj["message"]["chat"]["title"] | "";
    // Le sujet « eau » ne sert qu'a la publication : une commande
    // tapee dans le groupe n'est ni traitee ni signalee. Sans cette garde,
    // chaque message du groupe deviendrait une "tentative ignoree" notifiee
    // au proprietaire, et /niveau y repondrait dans le sujet General au lieu
    // de rester une conversation privee.
    if (!telegramCanalChatId.empty() && telegramCanalChatId == chatIdBuf) continue;
    MessageRecu message{chatIdBuf, expediteur, maj["message"]["text"] | ""};

    ChatsTelegram chats{telegramChatId, telegramChatsAutorises};
    ActionsTelegram actions = traiterMessage(message, chats, telegramNotifierInconnus, epochCourante(),
                                             avisInconnus, []() { return std::string(texteNiveau().c_str()); });
    for (const std::string& ligne : actions.journal) journaliser(String(ligne.c_str()));
    for (const EnvoiTelegram& envoi : actions.envois) {
      envoyerTelegramA(String(envoi.chat_id.c_str()), String(envoi.texte.c_str()));
    }
    if (actions.liste_modifiee) {
      telegramChatsAutorises = chats.autorises;
      persisterChatsAutorises();
    }
  }

  telegramOffsetInitialise = true;
}

WebServer serveur(80);

// État WiFi / redémarrage de sécurité
uint32_t depuisPerteWifiMs = 0;      // 0 = actuellement connecté
constexpr uint32_t WIFI_TIMEOUT_REDEMARRAGE_MS = 15UL * 60 * 1000; // 15 min
uint32_t dernierEssaiReconnexionMs = 0;
constexpr uint32_t INTERVALLE_RECONNEXION_MS = 10000; // non bloquant, retente toutes les 10s

// ---------------------------------------------------------------------
// Chien de garde matériel
// ---------------------------------------------------------------------
constexpr uint32_t WDT_TIMEOUT_S = 30;

// Memoire des alertes de niveau (alertes_niveau.h), persistee en NVS : un
// redemarrage -- perte WiFi > 15 min, capteur muet > 10 min, coupure
// secteur, flash OTA -- reprend l'episode en cours, il ne le rejoue pas.
// Une cle NVS par champ.
EtatAlertesNiveau alertesNiveau;

void chargerEtatAlertesNiveau() {
  alertesNiveau.bas_notifie = prefs.getBool("albasnot", false);
  alertesNiveau.bas_derniere_alerte_epoch_s = prefs.getUInt("albasdate", 0);
  alertesNiveau.retabli_notifie = prefs.getBool("alretnot", false);
  alertesNiveau.episode_ouvert = prefs.getBool("albasouv", false);
  alertesNiveau.critique_notifie = prefs.getBool("alcritnot", false);
  alertesNiveau.critique_derniere_alerte_epoch_s = prefs.getUInt("alcritdate", 0);
  alertesNiveau.a_sec_notifie = prefs.getBool("alsecnot", false);
  alertesNiveau.a_sec_derniere_alerte_epoch_s = prefs.getUInt("alsecdate", 0);
}

void sauvegarderEtatAlertesNiveau() {
  // Ecriture NVS seulement sur changement : ces transitions sont rares, et
  // ne doivent pas couter une ecriture a chaque tick.
  static EtatAlertesNiveau sauve;
  static bool initialise = false;
  if (initialise && sauve == alertesNiveau) return;
  initialise = true;
  sauve = alertesNiveau;
  prefs.putBool("albasnot", sauve.bas_notifie);
  prefs.putUInt("albasdate", sauve.bas_derniere_alerte_epoch_s);
  prefs.putBool("alretnot", sauve.retabli_notifie);
  prefs.putBool("albasouv", sauve.episode_ouvert);
  prefs.putBool("alcritnot", sauve.critique_notifie);
  prefs.putUInt("alcritdate", sauve.critique_derniere_alerte_epoch_s);
  prefs.putBool("alsecnot", sauve.a_sec_notifie);
  prefs.putUInt("alsecdate", sauve.a_sec_derniere_alerte_epoch_s);
}

// ---------------------------------------------------------------------
// Serie du niveau (serie_niveau.h) : ecriture, lecture et purge vivent dans
// le module ; ici, seulement la version LittleFS de l'interface "fichiers",
// le journal et le rendu SVG de /graphe.
// ---------------------------------------------------------------------
constexpr uint32_t FENETRE_GRAPHE_S = 7UL * 24 * 3600;

FichiersLittleFS fichiersLittleFS;
SerieNiveau serieNiveau(fichiersLittleFS);

// =======================================================================
// Lecture / parsing UART de la sonde
// =======================================================================
// Trame A02YYUW : [0xFF][Data_H][Data_L][Somme]
// Somme attendue = (0xFF + Data_H + Data_L) & 0xFF
// Resynchronisation : si la vérification échoue, on ne saute pas 4 octets
// d'un bloc, on redémarre la recherche d'en-tête un octet plus loin — un
// 0xFF peut apparaître par hasard dans un octet de donnée.
void ajouterMesureFenetre(uint16_t mm) {
  fenetreMesures[indexFenetre] = mm;
  indexFenetre = (indexFenetre + 1) % TAILLE_FENETRE_MEDIANE;
  if (nbMesuresRecues < TAILLE_FENETRE_MEDIANE) nbMesuresRecues++;
}

void calculerMedianeEtDispersion() {
  uint16_t copie[TAILLE_FENETRE_MEDIANE];
  uint8_t n = nbMesuresRecues;
  for (uint8_t i = 0; i < n; i++) copie[i] = fenetreMesures[i];
  std::sort(copie, copie + n);
  derniereMedianeMm = copie[n / 2];
  derniereDispersionMm = copie[n - 1] - copie[0];
}

void lireSonde() {
  static uint8_t etat = 0; // 0 = attente en-tête, 1..3 = octets de trame en cours
  static uint8_t trame[4];

  while (SerieSonde.available()) {
    uint8_t octet = SerieSonde.read();
    if (etat == 0) {
      if (octet == 0xFF) { trame[0] = octet; etat = 1; }
      // sinon : bruit avant l'en-tête, on ignore et on continue à chercher
    } else {
      trame[etat] = octet;
      etat++;
      if (etat == 4) {
        uint8_t sommeAttendue = (trame[0] + trame[1] + trame[2]) & 0xFF;
        if (sommeAttendue == trame[3]) {
          uint16_t distanceMm = (uint16_t(trame[1]) << 8) | trame[2];
          derniereDistanceBrute = distanceMm;
          if (distanceMm >= SONDE_DISTANCE_MIN_MM && distanceMm <= SONDE_DISTANCE_MAX_MM) {
            ajouterMesureFenetre(distanceMm);
            calculerMedianeEtDispersion();
            derniereMesureValideMs = millis();
            capteurMuet = false;
          }
          // hors zone morte / hors portée : trame valide mais mesure ignorée
        }
        // Resynchronisation : qu'elle soit bonne ou mauvaise, la trame est
        // consommée ; on repart en attente d'un nouvel en-tête 0xFF.
        etat = 0;
      }
    }
  }

  if (millis() - derniereMesureValideMs > SONDE_TIMEOUT_MUET_MS) {
    capteurMuet = true;
  }
}

// =======================================================================
// Conversion distance -> niveau de cuve : part du volume
// utile d'un cylindre couche. Le calcul vit dans niveau_cuve.cpp, teste
// nativement ; ici, seulement la lecture des reglages courants.
// =======================================================================
NiveauCuve niveauCourant() {
  GeometrieCuve g{CUVE_DIAMETRE_MM, CUVE_D_AXE_MM, dPleineMm, dVideMm, capaciteNominaleL};
  return niveauCuve((float)derniereMedianeMm, g);
}

float niveauPourcent() { return niveauCourant().pct; }
bool calibrationCoherente() { return niveauCourant().valide; }

// Texte du niveau courant : voir texteNiveau(const NiveauCuve&) dans
// niveau_cuve.h, la meme forme que celle des alertes de niveau.
String texteNiveau() {
  return String(texteNiveau(niveauCourant()).c_str());
}

// =======================================================================
// WiFi (reconnexion non bloquante) + NTP + mDNS + OTA
// =======================================================================
void demarrerWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(hostnameCourant.c_str());

  if (!dhcpCourant) {
    IPAddress ip, gw, masque;
    ip.fromString(ipCourante);
    gw.fromString(passerelleCourante.c_str());
    masque.fromString(masqueCourant.c_str());
    WiFi.config(ip, gw, masque);
  }

  WiFi.begin(ssidCourant.c_str(), motDePasseCourant.c_str());
}

void configurerOTA() {
  // Toujours actif : reseau domestique de confiance, pas d'authentification
  // requise (decision explicite). Si un mot de passe OTA est
  // quand meme renseigne, il protege cette seule voie de mise a jour --
  // simple bonus optionnel, plus une exigence.
  ArduinoOTA.setHostname(hostnameCourant.c_str());
  if (otaMotDePasseCourant.length() > 0) {
    ArduinoOTA.setPassword(otaMotDePasseCourant.c_str());
  }
  ArduinoOTA.begin();
}

void configurerNTP() {
  // AST4 : Guadeloupe, UTC-4 fixe, pas d'heure d'été -- la meme constante
  // fixe le jour local des fichiers de la serie du niveau.
  configTime(DECALAGE_HEURE_LOCALE_S, 0, "pool.ntp.org", "time.google.com");
}

// =======================================================================
// Page web + API JSON
// =======================================================================
// Etat courant, une ligne par sujet : partage par la page d'accueil (une
// ligne de tableau chacune) et la commande `etat` (une ligne de texte).
void decrireEtat(const std::function<void(const char*, const String&)>& ligne) {
  uint32_t ms = millis();
  ligne("Niveau", texteNiveau());
  ligne("Distance médiane", String(derniereMedianeMm) + " mm (dispersion " + String(derniereDispersionMm) + " mm)");
  ligne("Calibration", texteCalibration());
  ligne("Capteur", capteurMuet ? "muet" : "actif");
  ligne("Alertes eau", telegramCanalChatId.empty()
                           ? String("propriétaire et chats autorisés")
                           : String("groupe ") + String(telegramCanalChatId.c_str()) +
                                 (telegramCanalThreadId.empty()
                                      ? String("")
                                      : String(" sujet ") + String(telegramCanalThreadId.c_str())));
  ligne("Alertes niveau", String(decrireAlertesNiveau(consignesNiveau).resume.c_str()));
  ligne("Alerte niveau bas en cours",
        alertesNiveau.bas_notifie ? "oui (pas de nouvel envoi avant réarmement)" : "non");
  ligne("Palier critique en cours",
        alertesNiveau.critique_notifie ? "oui (pas de nouvel envoi avant retour au-dessus du seuil bas)" : "non");
  ligne("Palier à sec en cours",
        alertesNiveau.a_sec_notifie ? "oui (pas de nouvel envoi avant retour au-dessus du seuil bas)" : "non");
  ligne("Épisode de niveau bas",
        alertesNiveau.episode_ouvert ? "ouvert (l'annonce de rétablissement reste due)" : "aucun");
  ligne("Telegram", String((telegramBotToken.length() && telegramChatId.length()) ? "configuré" : "désactivé") +
                        (telegramChatsAutorises.length() ? String(", chats autorisés : ") + telegramChatsAutorises.c_str()
                                                         : String(", personne d'autre autorisé")) +
                        ", avis des tentatives ignorées " + (telegramNotifierInconnus ? "activé" : "désactivé"));
  ligne("WiFi", String(WiFi.status() == WL_CONNECTED ? "connecté" : "déconnecté") + " (" +
                    WiFi.localIP().toString() + ")");
  ligne("Uptime", String(ms / 1000) + " s");
  ligne("Version", FIRMWARE_VERSION);
}

String pageAccueil() {
  float pct = niveauPourcent();
  String html;
  html.reserve(4096);
  html += "<!doctype html><html><head><meta charset='utf-8'>";
  html += "<meta http-equiv='refresh' content='5'>";
  html += "<title>Niveau de cuve</title>";
  html += "<style>body{font-family:sans-serif;max-width:480px;margin:2rem auto;padding:0 1rem}"
          "table{width:100%;border-collapse:collapse}td{padding:.3rem .5rem;border-bottom:1px solid #ddd}"
          ".jauge{background:#eee;border-radius:6px;overflow:hidden;height:2rem;margin:1rem 0}"
          ".jauge>div{background:#2a7;height:100%;transition:width .3s;color:#fff;text-align:right;"
          "padding-right:.5rem;box-sizing:border-box;line-height:2rem}</style></head><body>";
  html += "<h1>Cuve tampon</h1>";
  if (calibrationCoherente()) {
    html += "<div class='jauge'><div style='width:" + String(pct, 0) + "%'>" + String(pct, 0) + "%</div></div>";
  } else {
    html += "<p><strong>Mesure impossible : calibration incohérente.</strong></p>";
  }
  html += "<table>";
  decrireEtat([&](const char* libelle, const String& valeur) {
    html += String("<tr><td>") + libelle + "</td><td>" + valeur + "</td></tr>";
  });
  html += "</table>";
  html += "<p><a href='/journal'>Journal technique</a> · "
          "<a href='/graphe'>Niveau 7 jours</a> · "
          "<a href='/commande'>Commande</a></p>";
  html += "</body></html>";
  return html;
}

// Page separee : la page d'accueil se rafraichit seule toutes les 5 s et
// est celle que n'importe qui consulte au quotidien -- y laisser le
// formulaire de commande l'exposait a une frappe accidentelle qui change
// durablement la configuration (raz, ip, etc.). Volontairement pas de lien
// depuis nulle part d'autre que ce lien discret en bas de page.
String pageCommande() {
  String html;
  html.reserve(512);
  html += "<!doctype html><html><head><meta charset='utf-8'>";
  html += "<title>Commande</title>";
  html += "<style>body{font-family:sans-serif;max-width:480px;margin:2rem auto;padding:0 1rem}</style></head><body>";
  html += "<p><a href='/'>&larr; Retour</a></p>";
  html += "<h1>Commande</h1>";
  html += "<form method='POST' action='/cli'>"
          "<input type='text' name='commande' placeholder='ex: vide' style='width:100%;margin-bottom:.5rem'>"
          "<button type='submit'>Envoyer</button></form>";
  html += "</body></html>";
  return html;
}

String pageApiJson() {
  // Nombres arrondis comme a l'affichage, plutot que 54.29999924.
  auto arrondi = [](float v, int decimales) { return serialized(String(v, decimales)); };
  JsonDocument d;
  // Calibration incoherente : null plutot que 0 -- un client qui ne lirait
  // que niveau_pct croirait sinon la cuve vide.
  NiveauCuve n = niveauCourant();
  if (n.valide) {
    d["niveau_pct"] = arrondi(n.pct, 1);
    d["volume_l"] = arrondi(n.litres, 1);
    d["volume_utile_l"] = arrondi(n.volume_utile_l, 1);
  } else {
    d["niveau_pct"] = nullptr;
    d["volume_l"] = nullptr;
    d["volume_utile_l"] = nullptr;
  }
  d["capacite_nominale_l"] = arrondi(capaciteNominaleL, 1);
  d["calibration_coherente"] = n.valide;
  d["distance_brute_mm"] = derniereDistanceBrute;
  d["distance_mediane_mm"] = derniereMedianeMm;
  d["d_pleine_mm"] = arrondi(dPleineMm, 1);
  d["d_vide_mm"] = arrondi(dVideMm, 1);
  d["dispersion_mm"] = derniereDispersionMm;
  d["capteur_muet"] = capteurMuet;
  d["seuil_niveau_bas_pct"] = arrondi(consignesNiveau.seuil_bas_pct, 0);
  d["seuil_retablissement_pct"] = arrondi(consignesNiveau.seuil_retablissement_pct, 0);
  d["seuil_critique_pct"] = arrondi(consignesNiveau.seuil_critique_pct, 0);
  d["seuil_rearmement_pct"] = arrondi(decrireAlertesNiveau(consignesNiveau).rearmement_pct, 0);
  d["rappel_alerte_h"] = consignesNiveau.rappel_max_s / 3600;
  d["alerte_niveau_bas_en_cours"] = alertesNiveau.bas_notifie;
  d["alerte_niveau_critique_en_cours"] = alertesNiveau.critique_notifie;
  d["alerte_niveau_a_sec_en_cours"] = alertesNiveau.a_sec_notifie;
  d["episode_niveau_bas_ouvert"] = alertesNiveau.episode_ouvert;
  d["wifi_ip"] = WiFi.localIP().toString();
  d["uptime_s"] = millis() / 1000;
  d["version"] = FIRMWARE_VERSION;
  String json;
  serializeJson(d, json);
  return json;
}

// Page du graphique (ticket #23). Rendu SVG cote serveur, sans JavaScript :
// la carte n'a pas a maintenir une bibliotheque de graphes, et la page reste
// lisible meme si le poste client n'execute rien.
String pageGraphe() {
  // Deux fenetres, une seule page : dessiner les deux graphes dans la meme
  // reponse doublerait la memoire utilisee pour un ecran qu'on ne regarde
  // pas. Le parametre garde le pic d'allocation identique.
  bool vue24h = serveur.hasArg("vue") && serveur.arg("vue") == "24h";
  const uint32_t fenetreS = vue24h ? 24UL * 3600 : FENETRE_GRAPHE_S;
  // 24 h : toutes les 4 h ; 7 jours : un repere par jour, bornes incluses.
  const int nbGraduations = vue24h ? 7 : (int)(FENETRE_GRAPHE_S / 86400) + 1;

  String html;
  html.reserve(14000);
  html += "<!doctype html><html><head><meta charset='utf-8'>";
  html += "<title>Niveau cuve - " + String(vue24h ? "24 h" : "7 jours") + "</title>";
  html += "<style>body{font-family:sans-serif;max-width:760px;margin:2rem auto;padding:0 1rem}"
          "svg{width:100%;height:auto;border:1px solid #ddd;border-radius:6px;background:#fff}"
          ".resume{color:#444;font-size:.9rem}</style></head><body>";
  html += "<p><a href='/'>&larr; Retour</a> · <a href='/graphe?vue=24h'>24 h</a> · "
          "<a href='/graphe'>7 jours</a></p>";
  html += "<h1>Niveau de la cuve, " +
          String(vue24h ? "dernières 24 heures" : "7 derniers jours") + "</h1>";

  const uint32_t finS = epochCourante();
  if (finS == 0) {
    html += "<p>Horloge non synchronisee (NTP) : l'axe des temps serait faux, "
            "le graphique est indisponible.</p></body></html>";
    return html;
  }
  const uint32_t debutS = finS - fenetreS;

  const int LARGEUR = 700;
  const int HAUTEUR = 240;
  const int MARGE_G = 36;
  const int MARGE_D = 10;
  const int MARGE_H = 12;
  const int MARGE_B = 22;
  const int ZONE_L = LARGEUR - MARGE_G - MARGE_D;
  const int ZONE_H = HAUTEUR - MARGE_H - MARGE_B;

  html += "<svg viewBox='0 0 " + String(LARGEUR) + " " + String(HAUTEUR) +
          "' xmlns='http://www.w3.org/2000/svg'>";

  // Grille horizontale, etiquettes de pourcentage.
  for (int pct = 0; pct <= 100; pct += 25) {
    int y = MARGE_H + (100 - pct) * ZONE_H / 100;
    html += "<line x1='" + String(MARGE_G) + "' y1='" + String(y) + "' x2='" +
            String(LARGEUR - MARGE_D) + "' y2='" + String(y) + "' stroke='#eee'/>";
    html += "<text x='" + String(MARGE_G - 6) + "' y='" + String(y + 3) +
            "' font-size='9' text-anchor='end' fill='#777'>" + String(pct) + "</text>";
  }

  // Reperes temporels : toutes les 4 h pour la vue 24 h, un par jour pour la
  // semaine. L'etiquette suit la fenetre, sinon 00:00 partout sur 7 jours.
  for (int i = 0; i < nbGraduations; i++) {
    uint32_t instant = debutS + (uint32_t)((uint64_t)i * fenetreS / (uint64_t)(nbGraduations - 1));
    time_t instantEpoch = (time_t)instant;
    struct tm reperes;
    localtime_r(&instantEpoch, &reperes);
    int x = MARGE_G + i * ZONE_L / (nbGraduations - 1);
    char etiquette[8];
    if (vue24h) {
      snprintf(etiquette, sizeof(etiquette), "%02d:%02d", reperes.tm_hour, reperes.tm_min);
    } else {
      snprintf(etiquette, sizeof(etiquette), "%02d/%02d", reperes.tm_mday, reperes.tm_mon + 1);
    }
    html += "<line x1='" + String(x) + "' y1='" + String(MARGE_H) + "' x2='" + String(x) +
            "' y2='" + String(HAUTEUR - MARGE_B) + "' stroke='#f4f4f4'/>";
    html += "<text x='" + String(x) + "' y='" + String(HAUTEUR - 6) +
            "' font-size='9' text-anchor='middle' fill='#777'>" + String(etiquette) + "</text>";
  }

  // Seuils d'alerte : c'est par rapport a eux que la courbe se lit.
  auto ligneSeuil = [&](float pct, const char* trait, const char* encre, const char* nom) {
    int y = MARGE_H + (int)((100.0f - pct) * ZONE_H / 100.0f);
    html += "<line x1='" + String(MARGE_G) + "' y1='" + String(y) + "' x2='" + String(LARGEUR - MARGE_D) +
            "' y2='" + String(y) + "' stroke='" + trait + "' stroke-dasharray='4 3'/>";
    html += "<text x='" + String(LARGEUR - MARGE_D - 2) + "' y='" + String(y - 3) +
            "' font-size='9' text-anchor='end' fill='" + encre + "'>" + nom + " " + String(pct, 0) + " %</text>";
  };
  const float seuilBasPct = consignesNiveau.seuil_bas_pct;
  if (seuilBasPct > 0 && seuilBasPct <= 100) ligneSeuil(seuilBasPct, "#e0a800", "#b58900", "bas");
  if (decrireAlertesNiveau(consignesNiveau).critique_actif) {
    ligneSeuil(consignesNiveau.seuil_critique_pct, "#c0392b", "#c0392b", "critique");
  }

  // Les points arrivent un par un, dans l'ordre : rien n'est garde en RAM
  // a part la trace elle-meme. Le module marque ou couper la ligne.
  String trace;
  trace.reserve(9000);
  bool segmentOuvert = false;
  ResumeSerie resume = serieNiveau.parcourir(debutS, finS, [&](const PointNiveau& p) {
    int x = MARGE_G + (int)((uint64_t)(p.epoch_s - debutS) * (uint64_t)ZONE_L / (uint64_t)fenetreS);
    int y = MARGE_H + (int)((100.0f - p.niveau_pct) * ZONE_H / 100.0f);
    if (segmentOuvert && p.apres_un_trou) {
      trace += "' fill='none' stroke='#2a7' stroke-width='1.5'/>";
      segmentOuvert = false;
    }
    if (!segmentOuvert) {
      trace += "<polyline points='";
      segmentOuvert = true;
    }
    trace += String(x) + "," + String(y) + " ";
  });
  if (segmentOuvert) trace += "' fill='none' stroke='#2a7' stroke-width='1.5'/>";
  html += trace;
  html += "</svg>";

  if (resume.nb_points > 0) {
    html += "<p class='resume'>" + String(resume.nb_points) + " points, min " + String(resume.min_pct, 0) +
            " %, max " + String(resume.max_pct, 0) + " %, moyenne " + String(resume.moyenne_pct, 0) +
            " %, actuel " + String(niveauPourcent(), 1) + " %.</p>";
  } else {
    html += "<p class='resume'>Aucun echantillon sur la fenetre : serie pas encore ecrite, "
            "capteur muet, ou horloge non synchronisee au moment des mesures.</p>";
  }
  if (resume.erreur_lecture) {
    html += "<p class='resume'>Lecture LittleFS incomplete : des fichiers existent mais "
            "n'ont pas pu etre ouverts.</p>";
  }
  html += "<p class='resume'>Un echantillon toutes les 15 min ; un trou de plus de 45 min "
          "coupe la trace.</p>";
  html += "<p><a href='/serie.csv'>Télécharger le CSV (8 jours)</a></p>";
  html += "</body></html>";
  return html;
}

// Export de la serie (ticket #24) : les 8 derniers jours exactement
// (8 x 24 h), dans un seul CSV chronologique, pour l'analyse hors de la
// carte. Lecture seule ; les lignes abimees sont ecartees comme au graphe.
String construireSerieCsv() {
  const uint32_t finS = epochCourante();
  if (finS == 0) return String();
  const uint32_t debutS = finS - (uint32_t)SerieNiveau::JOURS_CONSERVES * 86400UL;

  String csv;
  csv.reserve(20000);
  csv += "epoch,niveau_pct,distance_mm\n";
  serieNiveau.parcourir(debutS, finS, [&](const PointNiveau& p) {
    char ligne[48];
    snprintf(ligne, sizeof(ligne), "%lu,%.1f,%.1f\n", (unsigned long)p.epoch_s, p.niveau_pct, p.distance_mm);
    csv += ligne;
  });
  return csv;
}

void gererCli(); // voir la definition en bas de la section Commandes -- doit
                  // etre visible ici pour serveur.on("/cli", ...) ci-dessous

// Contenu brut d'un journal LittleFS, ou "(journal vide)".
WebServer::THandlerFunction servirJournal(const char* chemin) {
  return [chemin]() {
    File f = LittleFS.open(chemin, "r");
    String contenu;
    if (f) { contenu = f.readString(); f.close(); }
    serveur.send(200, "text/plain", contenu.length() ? contenu : "(journal vide)\n");
  };
}

void configurerServeurWeb() {
  serveur.on("/", HTTP_GET, []() { serveur.send(200, "text/html", pageAccueil()); });
  serveur.on("/commande", HTTP_GET, []() { serveur.send(200, "text/html", pageCommande()); });
  serveur.on("/api", HTTP_GET, []() { serveur.send(200, "application/json", pageApiJson()); });
  serveur.on("/graphe", HTTP_GET, []() { serveur.send(200, "text/html", pageGraphe()); });
  serveur.on("/serie.csv", HTTP_GET, []() {
    String csv = construireSerieCsv();
    if (csv.length() == 0) {
      serveur.send(503, "text/plain", "Serie indisponible : horloge non synchronisee (NTP).\n");
      return;
    }
    serveur.sendHeader("Content-Disposition", "attachment; filename=\"niveau-8jours.csv\"");
    serveur.send(200, "text/csv", csv);
  });
  serveur.on("/journal", HTTP_GET, servirJournal(JOURNAL_CHEMIN));
  serveur.on("/cli", HTTP_POST, gererCli);
  // gererCli() lit Origin (acces_cli.h) : le serveur ne garde que les
  // en-tetes demandes ici.
  static const char* entetesLus[] = {"Origin"};
  serveur.collectHeaders(entetesLus, 1);
  serveur.begin();
}

// =======================================================================
// Commandes (serie et, via /cli, WiFi) : le port
// serie disparait pour de bon une fois la carte installee a la cuve, donc
// chaque commande doit fonctionner identiquement sur les deux canaux.
// =======================================================================
// Print est la classe de base commune a HardwareSerial (le port serie) et
// a StreamString : un seul jeu de fonctions ci-dessous sert les deux
// canaux, il n'y a qu'a lui passer Serial ou une StreamString.

void afficherAide(Print& sortie) {
  sortie.print("Reglages: " + String(reglages.aide().c_str()) + "\n");
  sortie.println(F(
    "Commandes: ? etat reseau brut plein vide ip <a.b.c.d|auto> "
    "telegramautoriser <id> telegramretirer <id> reconnecter raz oublier reboot"));
}

void afficherEtat(Print& sortie) {
  decrireEtat([&](const char* libelle, const String& valeur) {
    sortie.print(String(libelle) + ": " + valeur + "\n");
  });
}

void afficherReseau(Print& sortie) {
  String msg;
  msg += "SSID: " + String(ssidCourant.c_str()) + "\n";
  msg += "Hostname: " + String(hostnameCourant.c_str()) + " (mDNS: " + String(hostnameCourant.c_str()) + ".local)\n";
  msg += "Mode: " + String(dhcpCourant ? "DHCP" : "IP fixe") + "\n";
  if (!dhcpCourant) {
    msg += "IP: " + ipCourante + "  Passerelle: " + String(passerelleCourante.c_str()) + "  Masque: " + String(masqueCourant.c_str()) + "\n";
  }
  msg += "OTA: actif\n";
  msg += "Telegram: " + String((telegramBotToken.length() && telegramChatId.length()) ? "configure" : "desactive") + "\n";
  if (telegramBotToken.length() && telegramChatId.length()) {
    String autorises = telegramChatsAutorises.length() ? String(telegramChatsAutorises.c_str()) : String("personne d'autre");
    msg += "Telegram chats autorises: " + autorises + " (/niveau + alertes de niveau de cuve)\n";
    msg += "Telegram avis des tentatives ignorees: " +
           String(telegramNotifierInconnus ? "active" : "desactive") + "\n";
  }
  sortie.print(msg);
}

void afficherBrut(Print& sortie) {
  String msg = "Derniere trame brute: " + String(derniereDistanceBrute) + " mm\n";
  msg += "Fenetre: ";
  for (uint8_t i = 0; i < nbMesuresRecues; i++) { msg += String(fenetreMesures[i]); msg += " "; }
  msg += "\n";
  sortie.print(msg);
}

// "oublier" : efface la config reseau/OTA en NVS -> repli explicite sur secrets.h.
// "raz" : efface la calibration en NVS -> repli sur les FALLBACK_* de secrets.h.
// Les reglages de chaque groupe sont marques dans la table (voir "Reglages").
void commandeOublier(Print& sortie) {
  reglages.effacerGroupe(GroupeReglage::Reseau);
  prefs.remove("usedhcp"); prefs.remove("ip"); // "ip" est hors de la table
  chargerAdresseIp();
  sortie.println(F("Config reseau/OTA effacee, repli sur secrets.h (redemarrage conseille)."));
}

void commandeRaz(Print& sortie) {
  reglages.effacerGroupe(GroupeReglage::Calibration);
  sortie.println(F("Calibration effacee, repli sur les valeurs par defaut."));
}

void traiterCommande(String ligne, Print& sortie) {
  ligne.trim();
  if (ligne.length() == 0) return;

  int espace = ligne.indexOf(' ');
  String mot = espace == -1 ? ligne : ligne.substring(0, espace);
  String arg = espace == -1 ? "" : ligne.substring(espace + 1);
  mot.toLowerCase();

  // Un reglage simple de la table : verifie, enregistre et repond.
  std::string reponse;
  if (reglages.appliquer(mot.c_str(), arg.c_str(), reponse)) {
    sortie.print(String(reponse.c_str()) + "\n");
    return;
  }

  // Le reste : les commandes qui font plus qu'enregistrer une valeur.
  if (mot == "?") afficherAide(sortie);
  else if (mot == "etat") afficherEtat(sortie);
  else if (mot == "reseau") afficherReseau(sortie);
  else if (mot == "brut") afficherBrut(sortie);
  else if (mot == "plein") {
    dPleineMm = derniereMedianeMm; prefs.putFloat("dpleine", dPleineMm);
    sortie.print("d_pleine = " + String(dPleineMm, 0) + " mm (mesure courante)\n");
  } else if (mot == "vide") {
    dVideMm = derniereMedianeMm; prefs.putFloat("dvide", dVideMm);
    sortie.print("d_vide = " + String(dVideMm, 0) + " mm (mesure courante)\n");
  } else if (mot == "telegramautoriser" || mot == "telegramretirer") {
    // Liste tenue par bot_telegram.cpp, avec les memes textes que "/allow".
    ResultatListe r = mot == "telegramautoriser" ? autoriserChat(telegramChatsAutorises, arg.c_str())
                                                 : retirerChat(telegramChatsAutorises, arg.c_str());
    if (r.liste_modifiee) persisterChatsAutorises();
    sortie.print(String(r.reponse.c_str()) + "\n");
  } else if (mot == "ip") {
    if (arg == "auto") {
      prefs.putBool("usedhcp", true); dhcpCourant = true;
      sortie.println(F("Retour au DHCP (reboot pour appliquer)."));
    } else {
      IPAddress test;
      if (!test.fromString(arg)) {
        sortie.println(F("IP invalide, ignoree."));
      } else {
        prefs.putString("ip", arg); prefs.putBool("usedhcp", false);
        ipCourante = arg; dhcpCourant = false;
        sortie.println(F("IP fixe enregistree (reboot pour appliquer). ATTENTION : une IP/passerelle/masque incorrects suivis de 'reboot' rendent l'appareil injoignable, sans filet de secours une fois installe."));
      }
    }
  } else if (mot == "reconnecter") {
    // Meme limite que 'reboot' ci-dessous cote HTTP : WiFi.disconnect()
    // coupe la connexion en cours avant que gererCli() ait pu repondre.
    // Accepte pareil.
    WiFi.disconnect();
    WiFi.reconnect();
    sortie.println(F("Reconnexion WiFi forcee."));
  } else if (mot == "raz") commandeRaz(sortie);
  else if (mot == "oublier") commandeOublier(sortie);
  else if (mot == "reboot") {
    // Cote HTTP, ce message n'atteindra jamais l'appelant : ESP.restart()
    // coupe la connexion avant que gererCli() ait pu renvoyer une reponse.
    // Accepte tel quel (ticket #10) : la coupure de connexion est
    // elle-meme le signal que la commande a ete executee.
    sortie.println(F("Redemarrage..."));
    delay(200);
    ESP.restart();
  }
  else sortie.println(F("Commande inconnue. Tapez ? pour l'aide."));
}

void traiterSerie() {
  static String tampon;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n') { traiterCommande(tampon, Serial); tampon = ""; }
    else if (c != '\r') tampon += c;
  }
}

// Equivalent WiFi des commandes serie. Pas d'authentification
// (decision explicite : reseau domestique de confiance, pas
// d'acces expose publiquement -- une compromission ici n'a pas d'impact
// juge significatif dans ce contexte). Seule une requete adressee au
// boitier lui-meme est executee (acces_cli.h) : une page d'un autre site
// ouverte sur un ordinateur de la maison ne peut pas commander le boitier.
void gererCli() {
  if (!requeteCliAutorisee(serveur.hostHeader().c_str(), serveur.header("Origin").c_str(), hostnameCourant,
                           WiFi.localIP().toString().c_str())) {
    serveur.send(403, "text/plain",
                 String("Requete refusee : ouvrez la page par http://") + hostnameCourant.c_str() +
                     ".local ou par l'adresse IP du boitier.\n");
    return;
  }
  if (!serveur.hasArg("commande")) {
    serveur.send(400, "text/plain", "Parametre 'commande' manquant.\n");
    return;
  }
  StreamString sortie;
  traiterCommande(serveur.arg("commande"), sortie);
  String texte = sortie;
  serveur.send(200, "text/plain", texte.length() ? texte : "OK (aucune sortie)\n");
}

// =======================================================================
// setup() / loop()
// =======================================================================
void setup() {
  Serial.begin(115200);
  // Correctif du bug "premiere commande non reconnue" : la banniere de
  // demarrage du moniteur PlatformIO (reset via DTR/RTS) peut laisser des
  // octets residuels dans le tampon RX avant que l'utilisateur ne tape sa
  // premiere commande. On purge ce tampon avant d'accepter quoi que ce soit.
  delay(50);
  while (Serial.available()) Serial.read();

  LittleFS.begin(true); // true = formate si jamais monte pour la premiere fois

  SerieSonde.begin(SONDE_BAUD, SERIAL_8N1, PIN_RX_SONDE, PIN_TX_SONDE);

  prefs.begin("cuve", false);
  reglages.charger();
  chargerAdresseIp();
  chargerChatsAutorises();
  chargerEtatAlertesNiveau();

  // Une consigne de niveau inexploitable n'empeche rien -- le module applique
  // un repli ou ignore le palier -- mais elle se dit une fois au demarrage
  // (tickets #18, #19), sinon un palier pourrait rester muet sans que
  // personne le sache.
  for (const std::string& incoherence : decrireAlertesNiveau(consignesNiveau).incoherences) {
    journaliser(String(incoherence.c_str()));
  }

  demarrerWifi();
  configurerNTP();
  configurerOTA();
  // MDNS.begin() et le serveur web démarrent dès que le WiFi est
  // effectivement connecté (voir loop()) : les lancer avant, alors que
  // l'interface n'a pas encore d'IP, échoue silencieusement sur ESP32.

  esp_task_wdt_init(WDT_TIMEOUT_S, true);
  esp_task_wdt_add(NULL);

  Serial.println(F("Nidlo demarre. Tapez ? pour l'aide."));
  journaliser("Demarrage");
  envoyerTelegram("Nidlo demarre.");
}

void loop() {
  esp_task_wdt_reset();

  lireSonde();

  // 0 tant que NTP n'a rien donne : la serie du niveau n'ecrit ni ne purge
  // rien, et le rappel maximal des alertes de niveau est ignore.
  uint32_t epochFiable = epochCourante();

  bool mesureFiable = !capteurMuet && calibrationCoherente();
  if (serieNiveau.echantillonner(epochFiable, niveauPourcent(), (float)derniereMedianeMm, mesureFiable) ==
      ResultatEchantillon::EchecEcriture) {
    journaliser("Serie niveau : ouverture impossible du fichier du jour");
  }
  int fichiersPurges = serieNiveau.purger(epochFiable);
  if (fichiersPurges > 0) {
    journaliser("Serie niveau : " + String(fichiersPurges) + " fichier(s) de plus de " +
                String(SerieNiveau::JOURS_CONSERVES) + " jours supprimes.");
  }

  // Alertes de niveau (alertes_niveau.h) : le module decide et ecrit les
  // avis ; ici, seulement le journal et l'envoi au proprietaire et aux chats
  // autorises. L'etat est persiste avant les envois, comme
  // avant l'extraction du module.
  std::vector<std::string> avisNiveau =
      avancerAlertesNiveau(niveauCourant(), !capteurMuet, consignesNiveau, epochFiable, alertesNiveau);
  sauvegarderEtatAlertesNiveau();
  for (const std::string& avis : avisNiveau) {
    String texte(avis.c_str());
    journaliser(texte);
    envoyerAlerteEau(texte);
  }

  // Calibration incoherente avec la cuve : la mesure est
  // ignoree, donc plus aucune alerte de niveau ne partira. Le proprietaire
  // seul doit le savoir, au demarrage comme au moment ou une commande la
  // rend incoherente. L'avis est retente (au plus une fois par minute) tant
  // qu'il n'est pas parti : au demarrage, le WiFi n'est pas encore pret.
  static bool calibrationIncoherenteVue = false;
  static bool avisCalibrationEnvoye = false;
  static uint32_t dernierEssaiAvisCalibrationMs = 0;
  if (calibrationCoherente()) {
    calibrationIncoherenteVue = false;
    avisCalibrationEnvoye = false;
  } else {
    if (!calibrationIncoherenteVue) {
      calibrationIncoherenteVue = true;
      journaliser("Calibration de la cuve : " + texteCalibration() + ".");
      dernierEssaiAvisCalibrationMs = millis() - 60000UL;
    }
    if (!avisCalibrationEnvoye && WiFi.status() == WL_CONNECTED &&
        millis() - dernierEssaiAvisCalibrationMs >= 60000UL) {
      dernierEssaiAvisCalibrationMs = millis();
      avisCalibrationEnvoye = envoyerTelegram("Calibration de la cuve : " + texteCalibration() + ".");
    }
  }

  traiterSerie();
  verifierCommandesTelegram();
  serveur.handleClient();
  ArduinoOTA.handle();

  // Reconnexion WiFi non bloquante + redemarrage de secours si trop longue
  static bool servicesReseauDemarres = false;
  if (WiFi.status() != WL_CONNECTED) {
    if (depuisPerteWifiMs == 0) depuisPerteWifiMs = millis();
    if (millis() - dernierEssaiReconnexionMs > INTERVALLE_RECONNEXION_MS) {
      dernierEssaiReconnexionMs = millis();
      WiFi.reconnect();
    }
    if (millis() - depuisPerteWifiMs > WIFI_TIMEOUT_REDEMARRAGE_MS) {
      Serial.println(F("WiFi perdu depuis >15 min, redemarrage."));
      journaliser("Redemarrage : WiFi perdu depuis >15 min");
      envoyerTelegram("Redemarrage : WiFi perdu depuis >15 min."); // echouera probablement, voir envoyerTelegram()
      delay(200);
      ESP.restart();
    }
  } else {
    depuisPerteWifiMs = 0;
    if (!servicesReseauDemarres) {
      MDNS.begin(hostnameCourant.c_str());
      configurerServeurWeb();
      servicesReseauDemarres = true;
    }
  }

  // Redemarrage de secours si le capteur est muet depuis trop longtemps
  if (capteurMuet && (millis() - derniereMesureValideMs > SONDE_MUET_REDEMARRAGE_MS)) {
    Serial.println(F("Capteur muet depuis >10 min, redemarrage."));
    journaliser("Redemarrage : capteur muet depuis >10 min");
    envoyerTelegram("Redemarrage : capteur muet depuis >10 min.");
    delay(200);
    ESP.restart();
  }
}
