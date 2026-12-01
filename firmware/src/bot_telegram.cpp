#include "bot_telegram.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <vector>

namespace {

std::string sansEspaces(const std::string& texte) {
  size_t g = texte.find_first_not_of(" \t");
  if (g == std::string::npos) return std::string();
  return texte.substr(g, texte.find_last_not_of(" \t") - g + 1);
}

bool contient(const std::vector<long long>& ids, long long id) {
  return std::find(ids.begin(), ids.end(), id) != ids.end();
}

// Les ids d'une liste "id1,id2" : les jetons vides ou non numeriques sont
// ignores -- une liste abimee a la main ne doit pas rendre le bot
// inutilisable, elle doit se nettoyer au premier ajout ou retrait.
std::vector<std::string> jetons(const std::string& liste) {
  std::vector<std::string> resultat;
  size_t debut = 0;
  while (debut <= liste.size()) {
    size_t fin = liste.find(',', debut);
    if (fin == std::string::npos) fin = liste.size();
    // espaces autour du jeton ("12, 34") : toleres, une commande tapee a
    // la main sur le port serie en contient facilement
    std::string jeton = sansEspaces(liste.substr(debut, fin - debut));
    if (!jeton.empty()) resultat.push_back(jeton);
    if (fin == liste.size()) break;
    debut = fin + 1;
  }
  return resultat;
}

// Un id de chat Telegram est un entier, negatif pour un groupe (-100...).
// La lecture est numerique des deux cotes : "007" et "7" sont le meme chat,
// et une sous-chaine n'est jamais confondue avec l'id complet. Les espaces
// autour sont toleres ici, pas seulement dans la liste : une commande tapee
// a la main sur le port serie en contient facilement.
bool lireId(const std::string& texte, long long& valeur) {
  std::string net = sansEspaces(texte);
  if (net.empty()) return false;

  size_t premierChiffre = (net[0] == '-') ? 1 : 0;
  if (premierChiffre >= net.size()) return false; // "-" seul
  for (size_t i = premierChiffre; i < net.size(); i++) {
    if (net[i] < '0' || net[i] > '9') return false;
  }
  errno = 0;
  char* finLecture = nullptr;
  long long lue = strtoll(net.c_str(), &finLecture, 10);
  if (errno == ERANGE || finLecture == nullptr || *finLecture != '\0') return false;
  valeur = lue;
  return true;
}

// Reconstruit la liste a partir de ses seuls ids valides et distincts :
// c'est ce qui la nettoie au passage.
std::vector<long long> idsValides(const std::string& liste) {
  std::vector<long long> resultat;
  for (const std::string& jeton : jetons(liste)) {
    long long valeur;
    if (lireId(jeton, valeur) && !contient(resultat, valeur)) resultat.push_back(valeur);
  }
  return resultat;
}

std::string composerListe(const std::vector<long long>& ids) {
  std::string liste;
  for (long long id : ids) {
    if (!liste.empty()) liste += ",";
    liste += std::to_string(id);
  }
  return liste;
}


bool chatAutorise(const std::string& proprietaire,
                  const std::string& liste,
                  const std::string& chatId) {
  long long demande;
  if (!lireId(chatId, demande)) return false;

  long long proprietaireValeur;
  if (lireId(proprietaire, proprietaireValeur) && proprietaireValeur == demande) return true;
  return contient(idsValides(liste), demande);
}

std::string tronquerTexte(const std::string& texte, size_t max) {
  if (max < 4) return std::string(); // pas la place pour la marque "..."
  std::string plat;
  plat.reserve(texte.size());
  for (char c : texte) {
    // Le journal et la notification sont des lignes : un texte multi-ligne
    // y casserait la lecture, et un texte controle pourrait y simuler une
    // ligne fabriquee.
    plat += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
  }
  if (plat.size() <= max) return plat;

  size_t coupe = max - 3; // place pour "..."
  // Une coupe au milieu d'un caractere UTF-8 (les accents d'un message
  // francais) laisserait un octet orphelin dans le journal.
  while (coupe > 0 && (static_cast<unsigned char>(plat[coupe]) & 0xC0) == 0x80) coupe--;
  return plat.substr(0, coupe) + "...";
}

bool memeChat(const std::string& a, const std::string& b) {
  long long va, vb;
  return lireId(a, va) && lireId(b, vb) && va == vb;
}

// Le premier message d'un chat inconnu est toujours signale, puis au plus
// un avis toutes les 6 h. Table pleine : le journal garde la trace, l'avis
// est sacrifie.
constexpr uint32_t AVIS_INCONNU_INTERVALLE_S = 6UL * 3600;

bool avisInconnuDu(AvisInconnus& memoire, const std::string& chatId, uint32_t epochS) {
  if (epochS == 0) return false; // pas d'horloge fiable : on n'invente pas un delai
  int libre = -1;
  for (int i = 0; i < AvisInconnus::TAILLE; i++) {
    AvisInconnus::Entree& e = memoire.entrees[i];
    if (e.chat_id == chatId) {
      if (epochS < e.dernier_avis_epoch_s) { // horloge revenue en arriere (resynchronisation NTP)
        e.dernier_avis_epoch_s = epochS;
        return false;
      }
      if (epochS - e.dernier_avis_epoch_s < AVIS_INCONNU_INTERVALLE_S) return false;
      e.dernier_avis_epoch_s = epochS;
      return true;
    }
    if (libre == -1 && e.chat_id.empty()) libre = i;
  }
  if (libre == -1) return false;
  memoire.entrees[libre].chat_id = chatId;
  memoire.entrees[libre].dernier_avis_epoch_s = epochS;
  return true;
}

}  // namespace

constexpr int AvisInconnus::TAILLE;

ResultatListe autoriserChat(std::string& liste, const std::string& chatId) {
  long long demande;
  if (!lireId(chatId, demande)) {
    return {"Id invalide : attendu l'id numerique d'un chat Telegram (negatif pour un groupe).", false};
  }
  std::vector<long long> actuels = idsValides(liste);
  bool dejaLa = contient(actuels, demande);
  // Deja present ou non, la liste est reecrite proprement (ids valides,
  // sans doublon), comme a chaque modification.
  if (!dejaLa) actuels.push_back(demande);
  std::string avant = liste;
  liste = composerListe(actuels);
  std::string reponse = dejaLa ? "Chat deja autorise. Chats autorises : " + liste
                               : "Chats autorises : " + liste +
                                     " (/niveau leur repond dans leur chat ; ils recoivent aussi les alertes de niveau de cuve).";
  return {reponse, liste != avant};
}

ResultatListe retirerChat(std::string& liste, const std::string& chatId) {
  long long demande;
  if (!lireId(chatId, demande)) return {"Ce chat n'etait pas dans la liste (liste inchangee).", false};
  std::vector<long long> actuels = idsValides(liste);
  bool retire = contient(actuels, demande);
  actuels.erase(std::remove(actuels.begin(), actuels.end(), demande), actuels.end());
  // Meme quand l'id demande etait absent, la liste ressort nettoyee : elle
  // ne contient plus que des ids valides et distincts.
  std::string avant = liste;
  liste = composerListe(actuels);
  if (!retire) return {"Ce chat n'etait pas dans la liste (liste inchangee).", liste != avant};
  return {"Chat retire. Chats autorises : " + (liste.empty() ? std::string("personne d'autre") : liste),
          liste != avant};
}

std::vector<std::string> destinatairesAlertes(const ChatsTelegram& chats) {
  std::vector<std::string> resultat;
  long long proprietaire = 0;
  bool proprietaireValide = lireId(chats.proprietaire, proprietaire);
  if (proprietaireValide) resultat.push_back(sansEspaces(chats.proprietaire));
  for (long long id : idsValides(chats.autorises)) {
    if (proprietaireValide && id == proprietaire) continue;
    resultat.push_back(std::to_string(id));
  }
  return resultat;
}

ActionsTelegram traiterMessage(const MessageRecu& m, ChatsTelegram& chats, bool notifierInconnus,
                               uint32_t epochS, AvisInconnus& memoire,
                               const std::function<std::string()>& texteNiveau) {
  ActionsTelegram actions;

  if (!chatAutorise(chats.proprietaire, chats.autorises, m.chat_id)) {
    // Toujours aucune reponse a l'expediteur : le bot ne confirme pas son
    // existence a un inconnu (ticket #14). Mais l'ignorance n'est plus muette
    // pour le proprietaire (ticket #16) : journal systematique, et un avis
    // qui nomme l'id a autoriser -- un message hostile ou enorme est
    // raccourci avant de remplir la flash ou de partir tel quel.
    std::string extrait = tronquerTexte(m.texte, 60);
    std::string qui = m.expediteur.empty() ? std::string("sans nom") : m.expediteur;
    actions.journal.push_back("Telegram ignore : chat " + m.chat_id + " (" + qui + ") : " + extrait);
    if (notifierInconnus && avisInconnuDu(memoire, m.chat_id, epochS)) {
      actions.envois.push_back({chats.proprietaire,
                                "Message Telegram ignore : chat " + m.chat_id + " (" + qui + ") : « " + extrait +
                                    " ».\nPour l'autoriser, repondez ici : /allow " + m.chat_id});
    }
    return actions;
  }

  if (m.texte == "/niveau") {
    // Reponse au chat qui a demande, pas au proprietaire : sinon un chat
    // autorise interrogerait le bot et c'est le proprietaire qui lirait.
    actions.envois.push_back({m.chat_id, "Niveau cuve : " + texteNiveau()});
  } else if (m.texte.compare(0, 6, "/allow") == 0 && memeChat(m.chat_id, chats.proprietaire)) {
    // Proprietaire seulement, pas chatAutorise() qui inclurait la liste :
    // autoriser est un pouvoir qui ne se delegue pas, sinon un chat autorise
    // pourrait a son tour en autoriser d'autres et la liste ne
    // voudrait plus rien dire.
    std::string id = sansEspaces(m.texte.substr(6));
    if (id.empty()) {
      actions.envois.push_back(
          {m.chat_id, "Usage : /allow <id>. L'id d'une tentative ignoree est donne dans l'avis correspondant."});
    } else {
      ResultatListe r = autoriserChat(chats.autorises, id);
      actions.liste_modifiee = r.liste_modifiee;
      actions.envois.push_back({m.chat_id, r.reponse});
    }
  } else if (!m.texte.empty()) {
    actions.envois.push_back({m.chat_id, "Commande non prise en charge. Seule /niveau est disponible."});
  }
  return actions;
}
