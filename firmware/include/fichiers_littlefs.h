#pragma once
// Version LittleFS de l'interface "fichiers" (fichiers.h), pour la carte.
// Arduino seulement : jamais compilee dans les tests natifs, qui utilisent
// leur propre version en memoire.

#include "fichiers.h"

class FichiersLittleFS : public Fichiers {
 public:
  bool ajouterLigne(const char* chemin, const char* ligne) override;
  Lecture lireLignes(const char* chemin, const std::function<void(const char*)>& ligne) override;
  void lister(const std::function<void(const char*)>& nom) override;
  bool supprimer(const char* chemin) override;
};
