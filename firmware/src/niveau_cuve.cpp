#include "niveau_cuve.h"

#include <cmath>

#include "texte_nombre.h"

// Part de la section du cylindre occupee par l'eau quand la surface est a
// distanceMm du capteur : aire du segment circulaire sous la surface,
// rapportee a l'aire du disque.
static float partDuDisqueSousLaSurface(float distanceMm, const GeometrieCuve& g) {
  float rayon = g.diametre_mm / 2.0f;
  float hauteur = (g.axe_mm + rayon) - distanceMm; // depuis le bas du cercle
  float x = hauteur / g.diametre_mm;
  if (x < 0.0f) x = 0.0f;
  if (x > 1.0f) x = 1.0f;
  float c = 1.0f - 2.0f * x;
  return (std::acos(c) - c * std::sqrt(1.0f - c * c)) / static_cast<float>(M_PI);
}

NiveauCuve niveauCuve(float distanceMm, const GeometrieCuve& g) {
  // Calibration incoherente avec la geometrie : mesure non fiable, jamais
  // 0 % (docs/adr/0011) -- 0 % declenche l'alerte "plus d'eau".
  float rayon = g.diametre_mm / 2.0f;
  bool reperesDansLeCercle = g.d_pleine_mm >= g.axe_mm - rayon && g.d_vide_mm <= g.axe_mm + rayon;
  if (g.d_vide_mm <= g.d_pleine_mm || !reperesDansLeCercle || g.capacite_l <= 0.0f) {
    return NiveauCuve{false, 0.0f, 0.0f, 0.0f};
  }

  float sousLeVide = partDuDisqueSousLaSurface(g.d_vide_mm, g);
  float volumeUtileL = g.capacite_l * (partDuDisqueSousLaSurface(g.d_pleine_mm, g) - sousLeVide);
  float litres = g.capacite_l * (partDuDisqueSousLaSurface(distanceMm, g) - sousLeVide);
  if (litres < 0.0f) litres = 0.0f;
  if (litres > volumeUtileL) litres = volumeUtileL;
  return NiveauCuve{true, litres / volumeUtileL * 100.0f, litres, volumeUtileL};
}

std::string texteNiveau(const NiveauCuve& n) {
  if (!n.valide) return "mesure impossible (calibration incohérente)";
  return texteNombre(n.pct, 1) + " % (" + texteNombre(n.litres, 0) + " L / " +
         texteNombre(n.volume_utile_l, 0) + " L)";
}
