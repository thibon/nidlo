#pragma once
// Mise en forme d'un nombre pour les textes produits par les modules natifs
// (niveau_cuve, alertes_niveau), qui ne peuvent pas utiliser String(x, n)
// d'Arduino. Meme arrondi que lui (au plus proche, moitie vers le haut),
// sans le remplissage a gauche que dtostrf ajoute sous 10 avec 0 decimale
// ("sous le seuil de  5 %").

#include <cmath>
#include <cstdio>
#include <string>

inline std::string texteNombre(float valeur, int decimales) {
  double puissance = std::pow(10.0, decimales);
  double arrondi = std::floor(std::fabs((double)valeur) * puissance + 0.5) / puissance;
  char tampon[32];
  snprintf(tampon, sizeof(tampon), "%s%.*f", (valeur < 0 && arrondi != 0) ? "-" : "", decimales, arrondi);
  return tampon;
}
