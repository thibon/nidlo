#include "serie_niveau.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "heure_locale.h"

constexpr uint32_t SerieNiveau::INTERVALLE_S;
constexpr uint32_t SerieNiveau::ECART_MAX_S;
constexpr int SerieNiveau::JOURS_CONSERVES;

namespace {

// Avant 2020, l'heure ne peut venir que d'une horloge non synchronisee :
// refuser evite d'ecrire et de relire des fichiers au nom invente.
constexpr uint32_t EPOCH_MIN_PLAUSIBLE = 1577836800UL; // 2020-01-01 UTC

// Le capteur A02YYUW est borne a 4500 mm. Au-dela, c'est une ligne tronquee
// ou un echo aberrant, pas une mesure.
constexpr float DISTANCE_MAX_MM = 10000.0f;

struct Date {
  int annee, mois, jour;
  long cle() const { return annee * 10000L + mois * 100L + jour; }
};

// Jour local d'un instant : l'heure de la maison est fixe (UTC-4, sans
// heure d'ete). gmtime_r, et non localtime_r, pour que le resultat ne
// depende pas du fuseau de la machine qui execute -- la carte comme le
// poste des tests.
Date jourLocal(uint32_t epochS) {
  time_t t = (time_t)epochS + DECALAGE_HEURE_LOCALE_S;
  struct tm j;
  gmtime_r(&t, &j);
  return Date{j.tm_year + 1900, j.tm_mon + 1, j.tm_mday};
}

std::string cheminDuJour(const Date& d) {
  char tampon[32];
  snprintf(tampon, sizeof(tampon), "/niveau-%04d-%02d-%02d.csv", d.annee, d.mois, d.jour);
  return tampon;
}

// "epoch,pct,distance" -> point. Refuse une ligne vide, tronquee (un champ
// manquant), un horodatage nul et les valeurs hors bornes : une ligne
// abimee doit etre ignoree, pas dessinee.
bool parserLigne(const char* ligne, PointNiveau& point) {
  if (ligne == nullptr || ligne[0] == '\0') return false;

  char* fin = nullptr;
  unsigned long epoch = strtoul(ligne, &fin, 10);
  if (fin == ligne || *fin != ',') return false;

  const char* debutPct = fin + 1;
  float pct = strtof(debutPct, &fin);
  if (fin == debutPct || *fin != ',') return false;

  const char* debutDistance = fin + 1;
  float distance = strtof(debutDistance, &fin);
  if (fin == debutDistance) return false;

  // Fin de ligne tolerante : un fichier relu par un autre outil peut
  // arriver avec \r\n.
  while (*fin == '\r' || *fin == '\n') fin++;
  if (*fin != '\0') return false;

  // NaN et inf echouent a ces comparaisons : refuses sans test explicite
  // (strtof accepte "nan" et "inf").
  if (!(pct >= 0.0f && pct <= 100.0f)) return false;
  if (!(distance > 0.0f && distance <= DISTANCE_MAX_MM)) return false;
  if (epoch == 0) return false;

  point.epoch_s = (uint32_t)epoch;
  point.niveau_pct = pct;
  point.distance_mm = distance;
  point.apres_un_trou = false;
  return true;
}

// Cle AAAAMMJJ d'un fichier de la serie, 0 pour tout autre fichier. Le nom
// arrive avec ou sans "/" initial (selon la version du coeur ESP32).
long cleDuFichier(const char* nom) {
  if (nom == nullptr) return 0;
  const char* base = (nom[0] == '/') ? nom + 1 : nom;
  if (strlen(base) != 21) return 0;  // "niveau-AAAA-MM-JJ.csv"
  if (strncmp(base, "niveau-", 7) != 0) return 0;
  if (strcmp(base + 17, ".csv") != 0) return 0;
  for (int i = 7; i < 17; i++) {
    bool tiret = (i == 11 || i == 14);
    if (tiret ? base[i] != '-' : (base[i] < '0' || base[i] > '9')) return 0;
  }
  return atol(base + 7) * 10000L + atol(base + 12) * 100L + atol(base + 15);
}

}  // namespace

ResultatEchantillon SerieNiveau::echantillonner(uint32_t epochS, float niveauPct, float distanceMm,
                                                bool mesureFiable) {
  if (!mesureFiable || epochS < EPOCH_MIN_PLAUSIBLE) return ResultatEchantillon::RienAFaire;
  if (dernierEchantillonEpochS_ != 0 && epochS >= dernierEchantillonEpochS_ &&
      epochS - dernierEchantillonEpochS_ < INTERVALLE_S) {
    return ResultatEchantillon::RienAFaire;
  }

  char ligne[48];
  int n = snprintf(ligne, sizeof(ligne), "%lu,%.1f,%.1f", (unsigned long)epochS, niveauPct, distanceMm);
  if (n <= 0 || (size_t)n >= sizeof(ligne)) return ResultatEchantillon::RienAFaire;
  if (!fichiers_.ajouterLigne(cheminDuJour(jourLocal(epochS)).c_str(), ligne)) {
    return ResultatEchantillon::EchecEcriture;
  }
  dernierEchantillonEpochS_ = epochS;
  return ResultatEchantillon::Ecrit;
}

ResumeSerie SerieNiveau::parcourir(uint32_t debutS, uint32_t finS,
                                   const std::function<void(const PointNiveau&)>& visiteur) {
  ResumeSerie resume;
  if (finS < debutS) return resume;

  float somme = 0.0f;
  uint32_t precedent = 0;
  const long dernierJour = jourLocal(finS).cle();

  // Un fichier par jour local : partir du jour de debutS et avancer d'un
  // jour a la fois. L'heure locale n'a pas d'heure d'ete, donc 86400 s
  // tombent toujours sur le jour suivant. L'ordre chronologique est garanti
  // sans tri en memoire.
  for (uint32_t instant = debutS;; instant += 86400UL) {
    Date jour = jourLocal(instant);
    Fichiers::Lecture lecture =
        fichiers_.lireLignes(cheminDuJour(jour).c_str(), [&](const char* ligne) {
          PointNiveau p;
          if (!parserLigne(ligne, p)) return;
          if (p.epoch_s < debutS || p.epoch_s > finS) return;
          p.apres_un_trou = resume.nb_points > 0 &&
                            (p.epoch_s <= precedent || p.epoch_s - precedent > ECART_MAX_S);
          if (resume.nb_points == 0 || p.niveau_pct < resume.min_pct) resume.min_pct = p.niveau_pct;
          if (resume.nb_points == 0 || p.niveau_pct > resume.max_pct) resume.max_pct = p.niveau_pct;
          somme += p.niveau_pct;
          resume.nb_points++;
          precedent = p.epoch_s;
          visiteur(p);
        });
    if (lecture == Fichiers::Lecture::Illisible) resume.erreur_lecture = true;
    if (jour.cle() >= dernierJour || instant > UINT32_MAX - 86400UL) break;
  }

  if (resume.nb_points > 0) resume.moyenne_pct = somme / resume.nb_points;
  return resume;
}

int SerieNiveau::purger(uint32_t epochS) {
  if (epochS < EPOCH_MIN_PLAUSIBLE) return 0;
  long aujourdhui = jourLocal(epochS).cle();
  if (aujourdhui == dernierJourPurge_) return 0;

  // Les fichiers strictement plus vieux que le jour d'il y a JOURS_CONSERVES
  // jours partent. Collection d'abord, suppression ensuite : retirer une
  // entree pendant le parcours du repertoire n'est pas sur.
  const long limite = jourLocal(epochS - (uint32_t)JOURS_CONSERVES * 86400UL).cle();
  std::vector<long> perimes;
  fichiers_.lister([&](const char* nom) {
    long cle = cleDuFichier(nom);
    if (cle != 0 && cle < limite) perimes.push_back(cle);
  });

  int supprimes = 0;
  for (long cle : perimes) {
    // Le chemin est reconstruit, jamais repris du listing : selon le coeur
    // ESP32, le nom liste n'a pas de "/" initial, et LittleFS refuse alors
    // la suppression sans rien dire.
    Date d{(int)(cle / 10000), (int)(cle / 100 % 100), (int)(cle % 100)};
    if (fichiers_.supprimer(cheminDuJour(d).c_str())) supprimes++;
  }
  dernierJourPurge_ = aujourdhui;
  return supprimes;
}
