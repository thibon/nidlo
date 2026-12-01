#pragma once
// Le bot Telegram, cote messages recus (tickets #14, #16 ; docs/adr/0008) :
// qui a le droit de l'interroger, ce qu'il repond, comment un inconnu est
// signale au proprietaire, et comment la liste des chats autorises se tient.
//
// Ce module decide et ecrit les textes ; il n'envoie rien. L'appelant
// (main.cpp) garde le transport -- HTTP, JSON, offset de getUpdates -- et
// execute les actions rendues. Sans dependance Arduino, teste nativement --
// voir ../test_native/test_bot_telegram.cpp.
//
// Cadre (ticket #14) : Telegram est un canal expose a internet, pas le LAN
// de confiance de docs/adr/0006. La surface de commande reste /niveau, plus
// /allow pour le proprietaire seul, et un expediteur non autorise ne recoit
// jamais aucune reponse.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Qui est qui. La liste tient en NVS dans une seule chaine "id1,id2" (vide =
// personne d'autre que le proprietaire). Un id de chat est un entier,
// negatif pour un groupe (-100...), et se compare comme un entier : "007"
// et "7" sont le meme chat, "-1001234" n'autorise pas "-10012345". Une
// liste abimee a la main est toleree, et nettoyee a la premiere
// modification.
struct ChatsTelegram {
  std::string proprietaire;
  std::string autorises;
};

struct MessageRecu {
  std::string chat_id;
  std::string expediteur;  // prenom, ou titre du groupe ; vide = sans nom
  std::string texte;
};

struct EnvoiTelegram {
  std::string chat_id;
  std::string texte;
};

// Ce que l'appelant doit faire pour un message recu, dans cet ordre :
// journaliser, envoyer, et persister la liste si elle a change.
struct ActionsTelegram {
  std::vector<std::string> journal;
  // Reponses au chat qui a ecrit, et avis au proprietaire.
  std::vector<EnvoiTelegram> envois;
  bool liste_modifiee = false;
};

// Memoire des avis envoyes au proprietaire pour des chats inconnus : un avis
// par chat toutes les 6 h au plus, sinon un inconnu insistant transforme le
// bot en robinet a notifications. En RAM seulement : un redemarrage
// re-signale au plus une fois chaque inconnu.
struct AvisInconnus {
  static constexpr int TAILLE = 8;
  struct Entree {
    std::string chat_id;
    uint32_t dernier_avis_epoch_s = 0;
  };
  Entree entrees[TAILLE];
};

// Traite un message recu. `chats.autorises` peut etre modifiee (/allow du
// proprietaire) : liste_modifiee le dit. `epochS` vaut 0 tant que
// l'horloge n'est pas synchronisee -- un inconnu va alors au journal
// seulement, plutot que de juger le delai de 6 h sur une base fausse.
// `texteNiveau` n'est appele que pour repondre a /niveau.
ActionsTelegram traiterMessage(const MessageRecu& message, ChatsTelegram& chats, bool notifierInconnus,
                               uint32_t epochS, AvisInconnus& memoire,
                               const std::function<std::string()>& texteNiveau);

// Tenue de la liste, partagee par /allow (Telegram) et telegramautoriser /
// telegramretirer (console) pour ne jamais avoir deux textes qui divergent.
struct ResultatListe {
  std::string reponse;
  bool liste_modifiee;
};
ResultatListe autoriserChat(std::string& liste, const std::string& chatId);
ResultatListe retirerChat(std::string& liste, const std::string& chatId);

// Destinataires des alertes de niveau de cuve : le proprietaire d'abord,
// puis chaque chat autorise valide, sans doublon (docs/adr/0008 : n'importe
// qui a la maison peut couper le robinet de la cuve).
std::vector<std::string> destinatairesAlertes(const ChatsTelegram& chats);
