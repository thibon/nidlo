#pragma once
// Interface "stockage" : ce dont un module natif a besoin de la NVS (cle ->
// valeur, qui survit au redemarrage). Deux versions : Preferences sur la
// carte (stockage_preferences.h) et une version en memoire dans les tests
// natifs.
//
// Chaque cle garde toujours le meme type : relire en entier une cle ecrite
// en nombre n'est pas defini sur la carte.

#include <cstdint>
#include <string>

class Stockage {
 public:
  virtual ~Stockage() {}

  virtual float lireNombre(const char* cle, float repli) = 0;
  virtual void ecrireNombre(const char* cle, float valeur) = 0;
  virtual uint32_t lireEntier(const char* cle, uint32_t repli) = 0;
  virtual void ecrireEntier(const char* cle, uint32_t valeur) = 0;
  virtual std::string lireTexte(const char* cle, const char* repli) = 0;
  virtual void ecrireTexte(const char* cle, const std::string& valeur) = 0;
  virtual bool lireBooleen(const char* cle, bool repli) = 0;
  virtual void ecrireBooleen(const char* cle, bool valeur) = 0;

  // Apres effacement, la lecture rend de nouveau le repli.
  virtual void effacer(const char* cle) = 0;
};
