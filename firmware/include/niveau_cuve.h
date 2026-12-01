#pragma once
// Conversion distance capteur -> niveau de cuve (docs/adr/0011).
//
// Le niveau de cuve est la part du volume utile -- l'eau entre le repere
// vide et le repere plein -- d'une cuve tampon traitee comme un cylindre
// couche parfait. Module sans dependance Arduino, teste nativement (voir ../test_native/test_niveau_cuve.cpp).
//
// Toutes les distances sont mesurees depuis la face du capteur, vers le
// bas, comme d_pleine et d_vide.

#include <string>

struct GeometrieCuve {
  float diametre_mm;   // diametre interieur du cylindre
  float axe_mm;        // distance face du capteur -> axe du cylindre
  float d_pleine_mm;   // repere plein
  float d_vide_mm;     // repere vide
  float capacite_l;    // capacite nominale : fixe la longueur du cylindre
};

struct NiveauCuve {
  bool valide;          // false : calibration incoherente avec la geometrie
  float pct;            // part du volume utile, 0-100
  float litres;         // eau au-dessus du repere vide
  float volume_utile_l; // eau entre les deux reperes
};

NiveauCuve niveauCuve(float distanceMm, const GeometrieCuve& g);

// "86.9 % (567 L / 652 L)" : le total est le volume utile, pas la capacite
// nominale -- la cuve ne descend jamais a 0 L ni ne monte a 850 L. Une
// calibration incoherente le dit plutot que d'afficher un faux 0 %.
std::string texteNiveau(const NiveauCuve& n);
