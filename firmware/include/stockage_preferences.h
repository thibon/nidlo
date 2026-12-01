#pragma once
// Version Preferences (NVS) de l'interface "stockage" (stockage.h), pour la
// carte. Arduino seulement : jamais compilee dans les tests natifs, qui
// utilisent leur propre version en memoire.

#include <Preferences.h>

#include "stockage.h"

class StockagePreferences : public Stockage {
 public:
  explicit StockagePreferences(Preferences& prefs) : prefs_(prefs) {}

  float lireNombre(const char* cle, float repli) override { return prefs_.getFloat(cle, repli); }
  void ecrireNombre(const char* cle, float valeur) override { prefs_.putFloat(cle, valeur); }
  uint32_t lireEntier(const char* cle, uint32_t repli) override { return prefs_.getUInt(cle, repli); }
  void ecrireEntier(const char* cle, uint32_t valeur) override { prefs_.putUInt(cle, valeur); }
  std::string lireTexte(const char* cle, const char* repli) override {
    return std::string(prefs_.getString(cle, repli).c_str());
  }
  void ecrireTexte(const char* cle, const std::string& valeur) override { prefs_.putString(cle, valeur.c_str()); }
  bool lireBooleen(const char* cle, bool repli) override { return prefs_.getBool(cle, repli); }
  void ecrireBooleen(const char* cle, bool valeur) override { prefs_.putBool(cle, valeur); }
  void effacer(const char* cle) override { prefs_.remove(cle); }

 private:
  Preferences& prefs_;
};
