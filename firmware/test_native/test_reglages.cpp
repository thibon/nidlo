// Suite de tests native (hote) des reglages simples (reglages.h), sans
// carte ESP32 requise.
//
// Compiler et executer -- voir lancer.sh pour l'ajustement de sysroot
// sur le mac de l'auteur :
//   GOOD=/Library/Developer/CommandLineTools/SDKs/MacOSX26.2.sdk/usr/include/c++/v1
//   clang++ -std=c++17 -isystem "$GOOD" -I../include ../src/reglages.cpp test_reglages.cpp -o /tmp/test_reglages && /tmp/test_reglages
// Sur un hote Linux :
//   g++ -std=c++17 -I../include ../src/reglages.cpp test_reglages.cpp -o /tmp/test_reglages && /tmp/test_reglages
//
// Les tests passent par la seule interface du module, avec une version en
// memoire de l'interface "stockage".

#include <cassert>
#include <cstdio>
#include <map>
#include <string>

#include "reglages.h"

class StockageEnMemoire : public Stockage {
 public:
  std::map<std::string, float> nombres;
  std::map<std::string, uint32_t> entiers;
  std::map<std::string, std::string> textes;
  std::map<std::string, bool> booleens;

  float lireNombre(const char* c, float repli) override { return nombres.count(c) ? nombres[c] : repli; }
  void ecrireNombre(const char* c, float v) override { nombres[c] = v; }
  uint32_t lireEntier(const char* c, uint32_t repli) override { return entiers.count(c) ? entiers[c] : repli; }
  void ecrireEntier(const char* c, uint32_t v) override { entiers[c] = v; }
  std::string lireTexte(const char* c, const char* repli) override { return textes.count(c) ? textes[c] : repli; }
  void ecrireTexte(const char* c, const std::string& v) override { textes[c] = v; }
  bool lireBooleen(const char* c, bool repli) override { return booleens.count(c) ? booleens[c] : repli; }
  void ecrireBooleen(const char* c, bool v) override { booleens[c] = v; }
  void effacer(const char* c) override {
    nombres.erase(c); entiers.erase(c); textes.erase(c); booleens.erase(c);
  }
  size_t taille() const { return nombres.size() + entiers.size() + textes.size() + booleens.size(); }
};

// Un petit firmware fictif : une ligne de chaque sorte.
struct Banc {
  StockageEnMemoire nvs;
  float dPleine = 0, reserve = 0, etalon = 0;
  uint32_t dureeMax = 0, rappel = 0;
  std::string ssid, motDePasse, passerelle;
  bool notifier = false;
  Reglages reglages;

  Banc()
      : reglages(nvs, {
            Reglage::nombre("dpleine", "dpleine", &dPleine, 150, "mm", "d_pleine").dansGroupe(GroupeReglage::Calibration),
            Reglage::nombre("d1etalon", "d1ipl", &etalon, 450, "impulsions/L", "D1", 1).dansGroupe(GroupeReglage::Calibration),
            Reglage::nombre("reserve", "reserve", &reserve, 50, "%", "réserve domestique"),
            Reglage::entier("dureemax", "dureemax", &dureeMax, 3600, "s", "durée max de cycle"),
            Reglage::entier("rappelalerte", "rappelmax", &rappel, 0, "h", "rappel", 3600),
            Reglage::texte("ssid", "ssid", &ssid, "maison", "SSID").dansGroupe(GroupeReglage::Reseau)
                .avecNote("reconnecter ou reboot pour appliquer"),
            Reglage::texte("motdepasse", "pass", &motDePasse, "", "mot de passe WiFi").dansGroupe(GroupeReglage::Reseau)
                .secret(),
            Reglage::adresse("passerelle", "gw", &passerelle, "192.168.1.1", "passerelle").dansGroupe(GroupeReglage::Reseau),
            Reglage::booleen("telegramnotifinconnus", "tgnotif", &notifier, true, "avis des tentatives ignorées"),
        }) {}

  std::string commande(const char* mot, const char* argument) {
    std::string reponse;
    bool connu = reglages.appliquer(mot, argument, reponse);
    assert(connu);
    return reponse;
  }
};

static void test_chargement_repli_puis_nvs() {
  Banc b;
  b.reglages.charger();
  assert(b.dPleine == 150 && b.reserve == 50 && b.dureeMax == 3600 && b.rappel == 0);
  assert(b.ssid == "maison" && b.passerelle == "192.168.1.1" && b.notifier);

  b.nvs.nombres["reserve"] = 45;
  b.nvs.textes["ssid"] = "cave";
  b.reglages.charger();
  assert(b.reserve == 45 && b.ssid == "cave");
}

static void test_commande_enregistre_et_repond() {
  Banc b;
  b.reglages.charger();
  assert(b.commande("reserve", "45") == "réserve domestique = 45 %");
  assert(b.reserve == 45);
  assert(b.nvs.nombres["reserve"] == 45);

  assert(b.commande("d1etalon", "455.5") == "D1 = 455.5 impulsions/L");
  assert(b.commande("dureemax", "1800") == "durée max de cycle = 1800 s");
  assert(b.nvs.entiers["dureemax"] == 1800);
  assert(b.commande("passerelle", "192.168.0.254") == "passerelle = 192.168.0.254");
  assert(b.commande("telegramnotifinconnus", "0") == "avis des tentatives ignorées = désactivé");
  assert(!b.notifier && b.nvs.booleens["tgnotif"] == false);
}

static void test_facteur_heures_tapees_secondes_stockees() {
  Banc b;
  assert(b.commande("rappelalerte", "6") == "rappel = 6 h");
  assert(b.rappel == 6UL * 3600);
  assert(b.nvs.entiers["rappelmax"] == 6UL * 3600);
}

static void test_argument_invalide_n_enregistre_rien() {
  // Le defaut d'origine : "seuilbas abc" reglait le seuil a 0 en silence.
  Banc b;
  b.reglages.charger();
  const char* mauvais[] = {"abc", "", "45%", "4 5", "nan", "inf"};
  for (const char* m : mauvais) {
    std::string reponse = b.commande("reserve", m);
    assert(reponse == "reserve : nombre attendu, <%>. Rien n'est enregistré.");
    assert(b.reserve == 50);
  }
  assert(b.commande("reserve", "-5") == "réserve domestique = -5 %"); // negatif : un vrai nombre

  assert(b.commande("dureemax", "-1").find("entier positif attendu") != std::string::npos);
  assert(b.commande("dureemax", "12.5").find("entier positif attendu") != std::string::npos);
  assert(b.commande("dureemax", "99999999999").find("entier positif attendu") != std::string::npos);
  assert(b.commande("rappelalerte", "4294967").find("entier positif attendu") != std::string::npos); // x3600 deborde
  assert(b.dureeMax == 3600 && b.rappel == 0);

  assert(b.commande("telegramnotifinconnus", "oui") == "telegramnotifinconnus : 0 ou 1 attendu. Rien n'est enregistré.");
  assert(b.notifier);

  const char* adresses[] = {"192.168.1", "192.168.1.256", "192.168.1.1.1", "a.b.c.d", "192..1.1", "", "192.168.1.1 "};
  for (const char* a : adresses) {
    assert(b.commande("passerelle", a).find("adresse attendue") != std::string::npos);
  }
  assert(b.passerelle == "192.168.1.1");
  assert(b.nvs.taille() == 1); // seul "reserve -5" a ete enregistre
}

static void test_texte_note_et_secret() {
  Banc b;
  assert(b.commande("ssid", "Ma Box") == "SSID = Ma Box (reconnecter ou reboot pour appliquer)");
  assert(b.ssid == "Ma Box");
  std::string reponse = b.commande("motdepasse", "s3cr3t");
  assert(reponse == "mot de passe WiFi enregistré");
  assert(reponse.find("s3cr3t") == std::string::npos);
  assert(b.motDePasse == "s3cr3t");
  assert(b.reglages.aide().find("s3cr3t") == std::string::npos);
  assert(b.commande("ssid", "") == "SSID =  (reconnecter ou reboot pour appliquer)"); // vide accepte
}

static void test_reponse_speciale() {
  StockageEnMemoire nvs;
  float seuil = 0;
  Reglages r(nvs, {Reglage::nombre("seuilbas", "seuilbas", &seuil, 50, "%", "seuil bas")
                       .avecReponse([&]() { return "Alertes niveau : alerte bas ≤ " + std::to_string((int)seuil) + " %"; })});
  std::string reponse;
  assert(r.appliquer("seuilbas", "45", reponse));
  assert(reponse == "Alertes niveau : alerte bas ≤ 45 %"); // calculee APRES enregistrement
}

static void test_commande_inconnue_laissee_a_l_appelant() {
  Banc b;
  std::string reponse = "inchange";
  assert(!b.reglages.appliquer("reboot", "", reponse));
  assert(!b.reglages.appliquer("RESERVE", "45", reponse)); // l'appelant met en minuscules
  assert(reponse == "inchange");
}

static void test_effacer_un_groupe() {
  Banc b;
  b.commande("dpleine", "170");
  b.commande("d1etalon", "460");
  b.commande("reserve", "45");
  b.commande("ssid", "cave");
  b.commande("passerelle", "10.0.0.1");

  // "raz" : la calibration seule revient a ses replis.
  b.reglages.effacerGroupe(GroupeReglage::Calibration);
  assert(b.dPleine == 150 && b.etalon == 450);
  assert(b.nvs.nombres.count("dpleine") == 0 && b.nvs.nombres.count("d1ipl") == 0);
  assert(b.reserve == 45 && b.ssid == "cave");

  // "oublier" : le reseau seul.
  b.reglages.effacerGroupe(GroupeReglage::Reseau);
  assert(b.ssid == "maison" && b.passerelle == "192.168.1.1");
  assert(b.reserve == 45);
}

static void test_aide_construite_a_partir_de_la_table() {
  Banc b;
  assert(b.reglages.aide() ==
         "dpleine <mm> d1etalon <impulsions/L> reserve <%> dureemax <s> rappelalerte <h> "
         "ssid <texte> motdepasse <texte> passerelle <a.b.c.d> telegramnotifinconnus <0|1>");
}

int main() {
  test_chargement_repli_puis_nvs();
  test_commande_enregistre_et_repond();
  test_facteur_heures_tapees_secondes_stockees();
  test_argument_invalide_n_enregistre_rien();
  test_texte_note_et_secret();
  test_reponse_speciale();
  test_commande_inconnue_laissee_a_l_appelant();
  test_effacer_un_groupe();
  test_aide_construite_a_partir_de_la_table();
  printf("OK : 9 tests passes (reglages)\n");
  return 0;
}
