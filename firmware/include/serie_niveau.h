#pragma once
// Serie du niveau (tickets #23, #24) : un echantillon du niveau de cuve
// toutes les 15 min, un fichier par jour local ("/niveau-AAAA-MM-JJ.csv"),
// conserve 8 jours. Relue par la page /graphe et par /serie.csv.
//
// Le module gere ses fichiers lui-meme, a travers l'interface "fichiers"
// (fichiers.h) : LittleFS sur la carte, une version en memoire dans les
// tests natifs (../test_native/test_serie_niveau.cpp). Sans dependance
// Arduino.

#include <cstdint>
#include <functional>

#include "fichiers.h"

struct PointNiveau {
  uint32_t epoch_s;
  float niveau_pct;
  float distance_mm;
  // Plus de 45 min depuis le point precedent (ou heure qui recule) : la
  // trace doit etre coupee ici. Un trou doit se voir comme un trou, pas
  // comme une ligne droite plausible -- c'est la difference entre "la cuve
  // n'a pas bouge" et "on n'a pas mesure". Toujours faux sur le premier
  // point d'une lecture.
  bool apres_un_trou;
};

struct ResumeSerie {
  int nb_points = 0;
  float min_pct = 0;
  float max_pct = 0;
  float moyenne_pct = 0;
  // Un fichier de la fenetre existe mais n'a pas pu etre lu : a dire plutot
  // qu'a masquer. Un fichier absent, lui, n'est qu'un jour sans mesure.
  bool erreur_lecture = false;
};

enum class ResultatEchantillon { Ecrit, RienAFaire, EchecEcriture };

class SerieNiveau {
 public:
  static constexpr uint32_t INTERVALLE_S = 15UL * 60;
  static constexpr uint32_t ECART_MAX_S = 45UL * 60;
  static constexpr int JOURS_CONSERVES = 8;

  explicit SerieNiveau(Fichiers& fichiers) : fichiers_(fichiers) {}

  // A appeler a chaque tick : n'ecrit qu'un point toutes les 15 min au plus.
  // Ni mesure fiable (capteur muet, calibration incoherente) ni horloge
  // synchronisee (epoch 0, ou avant 2020) : rien n'est ecrit -- un point a
  // 0 % ou date d'une annee inventee polluerait la serie pour une semaine.
  // Une horloge qui recule ne bloque pas l'ecriture : la cadence repart de
  // la nouvelle heure.
  ResultatEchantillon echantillonner(uint32_t epochS, float niveauPct, float distanceMm, bool mesureFiable);

  // Appelle `point` pour chaque echantillon de [debutS, finS], dans l'ordre
  // chronologique, et rend le resume de la fenetre. Les lignes abimees
  // (ecriture tronquee par une coupure secteur, valeurs hors bornes) sont
  // ignorees.
  ResumeSerie parcourir(uint32_t debutS, uint32_t finS, const std::function<void(const PointNiveau&)>& point);

  // A appeler a chaque tick : agit au plus une fois par jour local. Supprime
  // les fichiers de la serie plus vieux que JOURS_CONSERVES jours, et aucun
  // autre fichier. Rend le nombre de fichiers supprimes.
  int purger(uint32_t epochS);

 private:
  Fichiers& fichiers_;
  uint32_t dernierEchantillonEpochS_ = 0;
  long dernierJourPurge_ = 0; // AAAAMMJJ, 0 = jamais
};
