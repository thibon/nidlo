// Suite de tests native (hote) du bot Telegram (bot_telegram.h), sans carte
// ESP32 requise.
//
// Compiler et executer -- voir lancer.sh pour l'ajustement de sysroot
// sur le mac de l'auteur :
//   GOOD=/Library/Developer/CommandLineTools/SDKs/MacOSX26.2.sdk/usr/include/c++/v1
//   clang++ -std=c++17 -isystem "$GOOD" -I../include ../src/bot_telegram.cpp test_bot_telegram.cpp -o /tmp/test_bot_telegram && /tmp/test_bot_telegram
// Sur un hote Linux :
//   g++ -std=c++17 -I../include ../src/bot_telegram.cpp test_bot_telegram.cpp -o /tmp/test_bot_telegram && /tmp/test_bot_telegram
//
// Les tests passent par la seule interface du module : un message recu en
// entree, les actions rendues en sortie. Les regles de docs/adr/0008 y sont
// verifiees une par une.

#include <cassert>
#include <cstdio>
#include <string>

#include "bot_telegram.h"

static const uint32_t MAINTENANT = 2000000000UL;
static const uint32_t H = 3600UL;

// Verifie qu'une chaine est de l'UTF-8 bien forme : aucune sequence
// multi-octets tronquee (un accent coupe en deux dans le journal serait
// illisible).
static bool utf8Valide(const std::string& texte) {
  size_t i = 0;
  while (i < texte.size()) {
    unsigned char c = static_cast<unsigned char>(texte[i]);
    size_t suite = 0;
    if (c < 0x80) suite = 0;
    else if ((c & 0xE0) == 0xC0) suite = 1;
    else if ((c & 0xF0) == 0xE0) suite = 2;
    else if ((c & 0xF8) == 0xF0) suite = 3;
    else return false;
    for (size_t k = 1; k <= suite; k++) {
      if (i + k >= texte.size()) return false;
      if ((static_cast<unsigned char>(texte[i + k]) & 0xC0) != 0x80) return false;
    }
    i += suite + 1;
  }
  return true;
}

// Un bot dont le proprietaire est 100 et qui autorise 200.
struct Banc {
  ChatsTelegram chats{"100", "200"};
  AvisInconnus memoire;
  bool notifier = true;
  uint32_t epoch = MAINTENANT;

  ActionsTelegram recoit(const std::string& chat, const std::string& texte, const std::string& qui = "Alice") {
    return traiterMessage(MessageRecu{chat, qui, texte}, chats, notifier, epoch, memoire,
                          []() { return std::string("55.0 % (359 L / 652 L)"); });
  }
};

static bool envoieA(const ActionsTelegram& a, const std::string& chat) {
  for (const EnvoiTelegram& e : a.envois) {
    if (e.chat_id == chat) return true;
  }
  return false;
}

// ---------------------------------------------------------------------
// Qui est autorise
// ---------------------------------------------------------------------

static void test_niveau_repond_au_chat_qui_demande() {
  Banc b;
  ActionsTelegram a = b.recoit("100", "/niveau");
  assert(a.envois.size() == 1);
  assert(a.envois[0].chat_id == "100");
  assert(a.envois[0].texte == "Niveau cuve : 55.0 % (359 L / 652 L)");
  assert(a.journal.empty());

  // Un chat autorise recoit SA reponse, pas le proprietaire.
  a = b.recoit("200", "/niveau");
  assert(a.envois.size() == 1 && a.envois[0].chat_id == "200");
}

static void test_proprietaire_toujours_autorise() {
  Banc b;
  b.chats.autorises = "abc,,"; // liste abimee a la main
  assert(b.recoit("100", "/niveau").envois.size() == 1);
  b.chats.autorises = "";
  assert(b.recoit("100", "/niveau").envois.size() == 1);
}

static void test_ids_compares_comme_des_entiers() {
  Banc b;
  b.chats.autorises = " 007 , -1001234 ";
  assert(envoieA(b.recoit("7", "/niveau"), "7"));
  assert(envoieA(b.recoit("-1001234", "/niveau"), "-1001234"));
  // Une sous-chaine n'est jamais l'id complet.
  assert(!envoieA(b.recoit("-10012345", "/niveau"), "-10012345"));
  assert(!envoieA(b.recoit("70", "/niveau"), "70"));
}

static void test_telegram_non_configure_n_autorise_personne() {
  Banc b;
  b.chats = ChatsTelegram{"", ""};
  b.notifier = false;
  ActionsTelegram a = b.recoit("100", "/niveau");
  assert(a.envois.empty());
  assert(a.journal.size() == 1);
}

// ---------------------------------------------------------------------
// Un inconnu n'apprend rien, le proprietaire apprend tout (ADR 0008)
// ---------------------------------------------------------------------

static void test_un_inconnu_ne_recoit_jamais_de_reponse() {
  Banc b;
  const char* textes[] = {"/niveau", "/allow 999", "bonjour", ""};
  for (const char* t : textes) {
    ActionsTelegram a = b.recoit("999", t);
    assert(!envoieA(a, "999"));
    assert(a.journal.size() == 1);
    assert(!a.liste_modifiee);
  }
  assert(b.chats.autorises == "200");
}

static void test_journal_et_avis_d_un_inconnu() {
  Banc b;
  ActionsTelegram a = b.recoit("999", "salut\nle bot");
  assert(a.journal[0] == "Telegram ignore : chat 999 (Alice) : salut le bot");
  assert(a.envois.size() == 1);
  assert(a.envois[0].chat_id == "100");
  assert(a.envois[0].texte ==
         "Message Telegram ignore : chat 999 (Alice) : « salut le bot ».\nPour l'autoriser, repondez ici : /allow 999");

  a = b.recoit("998", "x", "");
  assert(a.journal[0] == "Telegram ignore : chat 998 (sans nom) : x");
}

static void test_un_avis_par_inconnu_toutes_les_6_heures() {
  Banc b;
  assert(b.recoit("999", "a").envois.size() == 1); // le premier est toujours signale
  b.epoch += H;
  ActionsTelegram a = b.recoit("999", "b");
  assert(a.envois.empty() && a.journal.size() == 1); // le journal, lui, garde tout
  assert(b.recoit("998", "c").envois.size() == 1);   // un autre inconnu a son propre delai
  b.epoch = MAINTENANT + 6 * H;
  assert(b.recoit("999", "d").envois.size() == 1);   // delai atteint

  // Horloge revenue en arriere : pas d'avis, et le delai repart de la.
  b.epoch = MAINTENANT;
  assert(b.recoit("999", "e").envois.empty());
  b.epoch = MAINTENANT + 5 * H;
  assert(b.recoit("999", "f").envois.empty());
  b.epoch = MAINTENANT + 6 * H;
  assert(b.recoit("999", "g").envois.size() == 1);
}

static void test_inconnu_au_journal_seulement_sans_horloge_ou_sans_place() {
  Banc b;
  b.epoch = 0; // NTP pas encore pret
  ActionsTelegram a = b.recoit("999", "a");
  assert(a.envois.empty() && a.journal.size() == 1);

  b.epoch = MAINTENANT;
  for (int i = 0; i < AvisInconnus::TAILLE; i++) {
    assert(b.recoit(std::to_string(900 + i), "a").envois.size() == 1);
  }
  a = b.recoit("950", "a"); // la memoire de 8 chats est pleine
  assert(a.envois.empty() && a.journal.size() == 1);

  Banc c;
  c.notifier = false; // telegramnotifinconnus 0
  a = c.recoit("999", "a");
  assert(a.envois.empty() && a.journal.size() == 1);
}

static void test_message_d_un_inconnu_raccourci() {
  Banc b;
  ActionsTelegram a = b.recoit("999", std::string(200, 'a'));
  const std::string prefixe = "Telegram ignore : chat 999 (Alice) : ";
  std::string extrait = a.journal[0].substr(prefixe.size());
  assert(extrait.size() == 60);
  assert(extrait.substr(57) == "...");

  // La coupe ne scinde jamais un accent, quelle que soit la frontiere.
  for (int decalage = 0; decalage < 4; decalage++) {
    std::string texte(decalage, 'a');
    for (int i = 0; i < 40; i++) texte += "é";
    Banc c;
    a = c.recoit("999", texte);
    assert(utf8Valide(a.journal[0]));
    assert(utf8Valide(a.envois[0].texte));
    assert(a.journal[0].size() <= prefixe.size() + 60);
  }
}

// ---------------------------------------------------------------------
// /allow : un pouvoir qui ne se delegue pas
// ---------------------------------------------------------------------

static void test_allow_par_le_proprietaire() {
  Banc b;
  ActionsTelegram a = b.recoit("100", "/allow 300");
  assert(a.liste_modifiee);
  assert(b.chats.autorises == "200,300");
  assert(a.envois.size() == 1 && a.envois[0].chat_id == "100");
  assert(a.envois[0].texte ==
         "Chats autorises : 200,300 (/niveau leur repond dans leur chat ; ils recoivent aussi les alertes de niveau de cuve).");
  assert(envoieA(b.recoit("300", "/niveau"), "300"));

  a = b.recoit("100", "/allow");
  assert(!a.liste_modifiee);
  assert(a.envois[0].texte == "Usage : /allow <id>. L'id d'une tentative ignoree est donne dans l'avis correspondant.");
}

static void test_allow_refuse_a_un_chat_autorise() {
  Banc b;
  ActionsTelegram a = b.recoit("200", "/allow 400");
  assert(!a.liste_modifiee);
  assert(b.chats.autorises == "200");
  assert(a.envois.size() == 1 && a.envois[0].chat_id == "200");
  assert(a.envois[0].texte == "Commande non prise en charge. Seule /niveau est disponible.");
}

static void test_allow_proprietaire_compare_comme_un_entier() {
  Banc b;
  b.chats.proprietaire = "0100";
  assert(b.recoit("100", "/allow 300").liste_modifiee);
}

static void test_autres_messages() {
  Banc b;
  ActionsTelegram a = b.recoit("200", "/aide");
  assert(a.envois[0].texte == "Commande non prise en charge. Seule /niveau est disponible.");
  a = b.recoit("200", ""); // photo, autocollant : pas de texte, pas de reponse
  assert(a.envois.empty() && a.journal.empty());
}

// ---------------------------------------------------------------------
// Tenue de la liste (console et /allow)
// ---------------------------------------------------------------------

static void test_autoriser() {
  std::string liste;
  ResultatListe r = autoriserChat(liste, "200");
  assert(r.liste_modifiee && liste == "200");
  r = autoriserChat(liste, " 0200 ");
  assert(!r.liste_modifiee && r.reponse == "Chat deja autorise. Chats autorises : 200");
  r = autoriserChat(liste, "-1001234567890");
  assert(liste == "200,-1001234567890");

  const char* invalides[] = {"", "abc", "-", "12a"};
  for (const char* id : invalides) {
    r = autoriserChat(liste, id);
    assert(!r.liste_modifiee);
    assert(r.reponse == "Id invalide : attendu l'id numerique d'un chat Telegram (negatif pour un groupe).");
  }

  // Pas de plafond : un sixieme chat, puis un douzieme, s'ajoutent.
  std::string longue = "1,2,3,4,5";
  r = autoriserChat(longue, "6");
  assert(r.liste_modifiee && longue == "1,2,3,4,5,6");
  for (const char* id : {"7", "8", "9", "10", "11", "12"}) autoriserChat(longue, id);
  assert(longue == "1,2,3,4,5,6,7,8,9,10,11,12");
  assert(autoriserChat(longue, "3").reponse.find("deja autorise") != std::string::npos);

  // Une liste abimee compte des chats, pas des jetons, et se nettoie.
  std::string abimee = "1,1,abc,,2";
  r = autoriserChat(abimee, "3");
  assert(r.liste_modifiee && abimee == "1,2,3");
}

static void test_retirer() {
  std::string liste = "200,300,400";
  ResultatListe r = retirerChat(liste, "300");
  assert(r.liste_modifiee && liste == "200,400");
  assert(r.reponse == "Chat retire. Chats autorises : 200,400");
  r = retirerChat(liste, "999");
  assert(!r.liste_modifiee && r.reponse == "Ce chat n'etait pas dans la liste (liste inchangee).");
  retirerChat(liste, "200");
  r = retirerChat(liste, "400");
  assert(liste.empty() && r.reponse == "Chat retire. Chats autorises : personne d'autre");
}

static void test_destinataires_des_alertes() {
  std::vector<std::string> d = destinatairesAlertes(ChatsTelegram{"100", "200, 100 ,abc,300,200"});
  assert(d.size() == 3);
  assert(d[0] == "100" && d[1] == "200" && d[2] == "300");
  assert(destinatairesAlertes(ChatsTelegram{"", "200"}).size() == 1);
  assert(destinatairesAlertes(ChatsTelegram{"", ""}).empty());
}

int main() {
  test_niveau_repond_au_chat_qui_demande();
  test_proprietaire_toujours_autorise();
  test_ids_compares_comme_des_entiers();
  test_telegram_non_configure_n_autorise_personne();
  test_un_inconnu_ne_recoit_jamais_de_reponse();
  test_journal_et_avis_d_un_inconnu();
  test_un_avis_par_inconnu_toutes_les_6_heures();
  test_inconnu_au_journal_seulement_sans_horloge_ou_sans_place();
  test_message_d_un_inconnu_raccourci();
  test_allow_par_le_proprietaire();
  test_allow_refuse_a_un_chat_autorise();
  test_allow_proprietaire_compare_comme_un_entier();
  test_autres_messages();
  test_autoriser();
  test_retirer();
  test_destinataires_des_alertes();
  printf("OK : 16 tests passes (bot_telegram)\n");
  return 0;
}
