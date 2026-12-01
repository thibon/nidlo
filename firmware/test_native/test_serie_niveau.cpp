// Suite de tests native (hote) de la serie du niveau (serie_niveau.h), sans
// carte ESP32 requise.
//
// Compiler et executer -- voir lancer.sh pour l'ajustement de sysroot
// sur le mac de l'auteur :
//   GOOD=/Library/Developer/CommandLineTools/SDKs/MacOSX26.2.sdk/usr/include/c++/v1
//   clang++ -std=c++17 -isystem "$GOOD" -I../include ../src/serie_niveau.cpp test_serie_niveau.cpp -o /tmp/test_serie_niveau && /tmp/test_serie_niveau
// Sur un hote Linux :
//   g++ -std=c++17 -I../include ../src/serie_niveau.cpp test_serie_niveau.cpp -o /tmp/test_serie_niveau && /tmp/test_serie_niveau
//
// Les tests passent par la seule interface du module, avec une version en
// memoire de l'interface "fichiers" qui imite LittleFS sur ESP32.

#include <cassert>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "serie_niveau.h"

// Imite LittleFS sur le coeur ESP32 2.x : tout chemin doit commencer par
// "/" (sinon l'operation echoue sans rien dire), et lister() rend les noms
// SANS ce "/" initial.
class FichiersEnMemoire : public Fichiers {
 public:
  std::map<std::string, std::vector<std::string>> contenu;
  std::set<std::string> illisibles;
  bool pleine = false;

  bool ajouterLigne(const char* chemin, const char* ligne) override {
    if (pleine || chemin[0] != '/') return false;
    contenu[chemin].push_back(ligne);
    return true;
  }
  Lecture lireLignes(const char* chemin, const std::function<void(const char*)>& ligne) override {
    if (chemin[0] != '/') return Lecture::Absent;
    auto it = contenu.find(chemin);
    if (it == contenu.end()) return Lecture::Absent;
    if (illisibles.count(chemin)) return Lecture::Illisible;
    for (const std::string& l : it->second) ligne(l.c_str());
    return Lecture::Lu;
  }
  void lister(const std::function<void(const char*)>& nom) override {
    for (const auto& f : contenu) nom(f.first.c_str() + 1);
  }
  bool supprimer(const char* chemin) override {
    if (chemin[0] != '/') return false;
    return contenu.erase(chemin) == 1;
  }
};

// 2026-11-12 00:00 heure locale (UTC-4) = 2026-11-12 04:00 UTC.
static const uint32_t MINUIT_12_NOV = 1794456000UL;
static const uint32_t H = 3600UL;
static const uint32_t JOUR = 86400UL;

static std::vector<PointNiveau> lire(SerieNiveau& serie, uint32_t debut, uint32_t fin, ResumeSerie* resume = nullptr) {
  std::vector<PointNiveau> points;
  ResumeSerie r = serie.parcourir(debut, fin, [&](const PointNiveau& p) { points.push_back(p); });
  if (resume) *resume = r;
  return points;
}

// ---------------------------------------------------------------------
// Ecriture
// ---------------------------------------------------------------------

static void test_ecrire_puis_relire() {
  FichiersEnMemoire fs;
  SerieNiveau serie(fs);
  assert(serie.echantillonner(MINUIT_12_NOV + 10 * H, 55.3f, 402.5f, true) == ResultatEchantillon::Ecrit);
  assert(serie.echantillonner(MINUIT_12_NOV + 10 * H + 15 * 60, 54.0f, 410.0f, true) == ResultatEchantillon::Ecrit);
  assert(fs.contenu["/niveau-2026-11-12.csv"].size() == 2);
  assert(fs.contenu["/niveau-2026-11-12.csv"][0] == "1794492000,55.3,402.5");

  ResumeSerie r;
  std::vector<PointNiveau> points = lire(serie, MINUIT_12_NOV, MINUIT_12_NOV + JOUR - 1, &r);
  assert(points.size() == 2);
  assert(points[0].epoch_s == MINUIT_12_NOV + 10 * H);
  assert(std::fabs(points[0].niveau_pct - 55.3f) < 0.01f);
  assert(std::fabs(points[1].distance_mm - 410.0f) < 0.01f);
  assert(r.nb_points == 2);
  assert(std::fabs(r.min_pct - 54.0f) < 0.01f);
  assert(std::fabs(r.max_pct - 55.3f) < 0.01f);
  assert(std::fabs(r.moyenne_pct - 54.65f) < 0.01f);
  assert(!r.erreur_lecture);
}

static void test_un_point_toutes_les_15_minutes_au_plus() {
  FichiersEnMemoire fs;
  SerieNiveau serie(fs);
  uint32_t t = MINUIT_12_NOV + 8 * H;
  assert(serie.echantillonner(t, 50, 400, true) == ResultatEchantillon::Ecrit);
  assert(serie.echantillonner(t + 60, 50, 400, true) == ResultatEchantillon::RienAFaire);
  assert(serie.echantillonner(t + 14 * 60 + 59, 50, 400, true) == ResultatEchantillon::RienAFaire);
  assert(serie.echantillonner(t + 15 * 60, 50, 400, true) == ResultatEchantillon::Ecrit);
  assert(fs.contenu["/niveau-2026-11-12.csv"].size() == 2);
}

static void test_une_horloge_qui_recule_ne_bloque_pas_l_ecriture() {
  FichiersEnMemoire fs;
  SerieNiveau serie(fs);
  uint32_t t = MINUIT_12_NOV + 8 * H;
  assert(serie.echantillonner(t, 50, 400, true) == ResultatEchantillon::Ecrit);
  // Resynchronisation NTP : une heure en arriere. La cadence repart de la
  // nouvelle valeur au lieu d'attendre que l'horloge rattrape l'ancienne.
  assert(serie.echantillonner(t - H, 50, 400, true) == ResultatEchantillon::Ecrit);
  assert(serie.echantillonner(t - H + 60, 50, 400, true) == ResultatEchantillon::RienAFaire);
}

static void test_rien_sans_mesure_fiable_ni_horloge() {
  FichiersEnMemoire fs;
  SerieNiveau serie(fs);
  assert(serie.echantillonner(MINUIT_12_NOV, 0, 400, false) == ResultatEchantillon::RienAFaire);
  assert(serie.echantillonner(0, 50, 400, true) == ResultatEchantillon::RienAFaire);
  assert(serie.echantillonner(1200, 50, 400, true) == ResultatEchantillon::RienAFaire); // 1970, NTP pas pret
  assert(fs.contenu.empty());
  // Un refus ne retarde pas le premier vrai point.
  assert(serie.echantillonner(MINUIT_12_NOV, 50, 400, true) == ResultatEchantillon::Ecrit);
}

static void test_un_fichier_par_jour_local() {
  FichiersEnMemoire fs;
  SerieNiveau serie(fs);
  // 23:00 locale le 11 = 03:00 UTC le 12 : c'est le jour LOCAL qui compte.
  serie.echantillonner(MINUIT_12_NOV - H, 50, 400, true);
  serie.echantillonner(MINUIT_12_NOV + H, 50, 400, true);
  // Changement d'annee et de mois au passage.
  serie.echantillonner(1798776000UL, 50, 400, true); // 2027-01-01 00:00 locale
  serie.echantillonner(1772337600UL, 50, 400, true); // 2026-03-01 00:00 locale (apres un 28 fevrier)
  assert(fs.contenu.count("/niveau-2026-11-11.csv") == 1);
  assert(fs.contenu.count("/niveau-2026-11-12.csv") == 1);
  assert(fs.contenu.count("/niveau-2027-01-01.csv") == 1);
  assert(fs.contenu.count("/niveau-2026-03-01.csv") == 1);
}

static void test_echec_d_ecriture_signale_et_retente() {
  FichiersEnMemoire fs;
  SerieNiveau serie(fs);
  fs.pleine = true;
  assert(serie.echantillonner(MINUIT_12_NOV, 50, 400, true) == ResultatEchantillon::EchecEcriture);
  fs.pleine = false;
  assert(serie.echantillonner(MINUIT_12_NOV + 60, 50, 400, true) == ResultatEchantillon::Ecrit);
}

// ---------------------------------------------------------------------
// Lecture d'une fenetre
// ---------------------------------------------------------------------

static void test_fenetre_a_cheval_sur_deux_jours() {
  FichiersEnMemoire fs;
  SerieNiveau serie(fs);
  // Trois jours complets, un point par heure.
  for (uint32_t t = MINUIT_12_NOV - 2 * JOUR; t < MINUIT_12_NOV + JOUR; t += H) {
    serie.echantillonner(t, 50, 400, true);
  }
  // Les dernieres 24 h vues a 12:00 le 12 : de 12:00 le 11 a 12:00 le 12.
  uint32_t fin = MINUIT_12_NOV + 12 * H;
  std::vector<PointNiveau> points = lire(serie, fin - JOUR, fin);
  assert(points.size() == 25); // bornes incluses
  assert(points.front().epoch_s == fin - JOUR);
  assert(points.back().epoch_s == fin);
  for (size_t i = 1; i < points.size(); i++) assert(points[i].epoch_s > points[i - 1].epoch_s);
}

static void test_un_trou_coupe_la_trace() {
  FichiersEnMemoire fs;
  SerieNiveau serie(fs);
  uint32_t t = MINUIT_12_NOV + 8 * H;
  serie.echantillonner(t, 50, 400, true);
  serie.echantillonner(t + 15 * 60, 50, 400, true);
  serie.echantillonner(t + 60 * 60, 50, 400, true);  // 45 min apres : pas un trou
  serie.echantillonner(t + 106 * 60, 50, 400, true); // 46 min apres : un trou
  std::vector<PointNiveau> points = lire(serie, t, t + 2 * H);
  assert(points.size() == 4);
  assert(!points[0].apres_un_trou);
  assert(!points[1].apres_un_trou);
  assert(!points[2].apres_un_trou);
  assert(points[3].apres_un_trou);
}

static void test_lignes_abimees_ignorees() {
  FichiersEnMemoire fs;
  SerieNiveau serie(fs);
  fs.contenu["/niveau-2026-11-12.csv"] = {
      "1794492000,55.3,402.5",
      "",                        // ligne vide
      "1794492900,55.3",         // tronquee en pleine ecriture (coupure secteur)
      "1794492900,55.3,",        // idem
      "1794493800,150,400",      // pourcentage hors bornes
      "1794493800,nan,400",      // strtof accepte nan
      "1794493800,50,0",         // distance nulle
      "0,50,400",                // horodatage nul
      "abc,def,ghi",
      "1794494700,54.0,410.0\r", // relu avec une fin de ligne Windows
  };
  ResumeSerie r;
  std::vector<PointNiveau> points = lire(serie, MINUIT_12_NOV, MINUIT_12_NOV + JOUR - 1, &r);
  assert(points.size() == 2);
  assert(r.nb_points == 2);
  assert(!r.erreur_lecture);
}

static void test_fichier_illisible_signale_fichier_absent_non() {
  FichiersEnMemoire fs;
  SerieNiveau serie(fs);
  ResumeSerie r;
  lire(serie, MINUIT_12_NOV - 7 * JOUR, MINUIT_12_NOV, &r); // aucun fichier : des jours sans mesure
  assert(r.nb_points == 0 && !r.erreur_lecture);

  serie.echantillonner(MINUIT_12_NOV - 3 * JOUR, 50, 400, true);
  serie.echantillonner(MINUIT_12_NOV - JOUR, 50, 400, true);
  fs.illisibles.insert("/niveau-2026-11-09.csv");
  lire(serie, MINUIT_12_NOV - 7 * JOUR, MINUIT_12_NOV, &r);
  assert(r.nb_points == 1);
  assert(r.erreur_lecture);
}

// ---------------------------------------------------------------------
// Purge
// ---------------------------------------------------------------------

static void test_purge_garde_huit_jours_et_ne_touche_qu_a_la_serie() {
  FichiersEnMemoire fs;
  SerieNiveau serie(fs);
  for (int i = 0; i < 12; i++) serie.echantillonner(MINUIT_12_NOV - i * JOUR + 6 * H, 50, 400, true);
  fs.contenu["/journal.log"] = {"[..] Demarrage"};
  fs.contenu["/journal_quotidien.csv"] = {"date,d1_l"};
  fs.contenu["/niveau-notes.txt"] = {"a garder"};
  assert(fs.contenu.size() == 15);

  // Le 12 : le jour d'il y a 8 jours est le 4 -- le 4 reste, le 3 et avant partent.
  assert(serie.purger(MINUIT_12_NOV + 8 * H) == 3);
  assert(fs.contenu.count("/niveau-2026-11-04.csv") == 1);
  assert(fs.contenu.count("/niveau-2026-11-03.csv") == 0);
  assert(fs.contenu.count("/niveau-2026-11-01.csv") == 0);
  assert(fs.contenu.count("/journal.log") == 1);
  assert(fs.contenu.count("/journal_quotidien.csv") == 1);
  assert(fs.contenu.count("/niveau-notes.txt") == 1);

  // Une seule purge par jour local.
  assert(serie.purger(MINUIT_12_NOV + 20 * H) == 0);
  assert(fs.contenu.count("/niveau-2026-11-04.csv") == 1);

  // Le lendemain, le 4 part a son tour.
  assert(serie.purger(MINUIT_12_NOV + JOUR + 60) == 1);
  assert(fs.contenu.count("/niveau-2026-11-04.csv") == 0);
}

static void test_pas_de_purge_sans_horloge() {
  FichiersEnMemoire fs;
  SerieNiveau serie(fs);
  fs.contenu["/niveau-2020-01-01.csv"] = {"1577851200,50,400"};
  assert(serie.purger(0) == 0);
  assert(serie.purger(1200) == 0);
  assert(fs.contenu.size() == 1);
}

int main() {
  test_ecrire_puis_relire();
  test_un_point_toutes_les_15_minutes_au_plus();
  test_une_horloge_qui_recule_ne_bloque_pas_l_ecriture();
  test_rien_sans_mesure_fiable_ni_horloge();
  test_un_fichier_par_jour_local();
  test_echec_d_ecriture_signale_et_retente();
  test_fenetre_a_cheval_sur_deux_jours();
  test_un_trou_coupe_la_trace();
  test_lignes_abimees_ignorees();
  test_fichier_illisible_signale_fichier_absent_non();
  test_purge_garde_huit_jours_et_ne_touche_qu_a_la_serie();
  test_pas_de_purge_sans_horloge();
  printf("OK : 12 tests passes (serie_niveau)\n");
  return 0;
}
