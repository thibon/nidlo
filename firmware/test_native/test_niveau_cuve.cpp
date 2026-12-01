// Suite de tests native (hote) pour la conversion distance -> niveau de
// cuve (docs/adr/0011), sans carte ESP32 requise.
//
// Compiler et executer -- voir lancer.sh pour l'ajustement de sysroot
// sur le mac de l'auteur :
//   GOOD=/Library/Developer/CommandLineTools/SDKs/MacOSX26.2.sdk/usr/include/c++/v1
//   clang++ -std=c++17 -isystem "$GOOD" -I../include ../src/niveau_cuve.cpp test_niveau_cuve.cpp -o /tmp/test_niveau_cuve && /tmp/test_niveau_cuve
// Sur un hote Linux :
//   g++ -std=c++17 -I../include ../src/niveau_cuve.cpp test_niveau_cuve.cpp -o /tmp/test_niveau_cuve && /tmp/test_niveau_cuve
//
// Les valeurs attendues viennent d'un calcul independant (aire d'un
// segment circulaire, faite a part), pas du code teste.

#include <cassert>
#include <cmath>
#include <cstdio>

#include "niveau_cuve.h"

// La cuve tampon reelle : 870 mm de diametre interieur, axe 425 mm sous le
// capteur, reperes releves a 170 et 740 mm, 850 L de capacite nominale.
static const GeometrieCuve CUVE = {870.0f, 425.0f, 170.0f, 740.0f, 850.0f};

static bool proche(float a, float b, float tolerance) {
  return std::fabs(a - b) <= tolerance;
}

static void test_mesure_reelle_en_part_du_volume_utile() {
  NiveauCuve n = niveauCuve(249.0f, CUVE);
  assert(n.valide);
  assert(proche(n.pct, 86.94f, 0.05f));
  assert(proche(n.litres, 567.0f, 0.5f));
  assert(proche(n.volume_utile_l, 652.2f, 0.5f));
}

static void test_reperes_et_plafonnement() {
  assert(proche(niveauCuve(170.0f, CUVE).pct, 100.0f, 0.01f));
  assert(proche(niveauCuve(740.0f, CUVE).pct, 0.0f, 0.01f));

  // Au-dessus du repere plein (vague, condensation) : jamais plus de 100 %,
  // jamais plus que le volume utile.
  NiveauCuve trop = niveauCuve(150.0f, CUVE);
  assert(trop.valide);
  assert(trop.pct == 100.0f);
  assert(proche(trop.litres, trop.volume_utile_l, 0.001f));

  // Sous le repere vide (le plateau a 744 mm d'une pompe a sec) : 0 %,
  // jamais negatif -- c'est ce 0 % qui declenche l'alerte "plus d'eau".
  NiveauCuve sec = niveauCuve(744.0f, CUVE);
  assert(sec.valide);
  assert(sec.pct == 0.0f);
  assert(sec.litres == 0.0f);
}

// Une calibration incoherente ne doit jamais produire 0 % : ce 0 %
// enverrait "plus d'eau, coupez le robinet" sur une cuve peut-etre pleine.
// Elle rend la mesure non valide, comme un capteur muet.
static void test_calibration_incoherente_non_valide() {
  GeometrieCuve inversee = CUVE;
  inversee.d_pleine_mm = 740.0f;
  inversee.d_vide_mm = 170.0f;
  assert(!niveauCuve(400.0f, inversee).valide);

  GeometrieCuve egale = CUVE;
  egale.d_vide_mm = egale.d_pleine_mm;
  assert(!niveauCuve(400.0f, egale).valide);

  // Le cercle va de -10 mm (sommet, au-dessus de la face du capteur) a
  // 860 mm (bas) : un repere hors de cet intervalle est hors de la cuve.
  GeometrieCuve videSousLeFond = CUVE;
  videSousLeFond.d_vide_mm = 900.0f;
  assert(!niveauCuve(400.0f, videSousLeFond).valide);

  GeometrieCuve pleinAuDessusDuSommet = CUVE;
  pleinAuDessusDuSommet.d_pleine_mm = -20.0f;
  assert(!niveauCuve(400.0f, pleinAuDessusDuSommet).valide);

  // "volume 0" laisse un volume utile nul : pas de pourcentage possible.
  GeometrieCuve sansCapacite = CUVE;
  sansCapacite.capacite_l = 0.0f;
  assert(!niveauCuve(400.0f, sansCapacite).valide);

  // Les bords exacts du cercle restent coherents.
  GeometrieCuve auxBords = CUVE;
  auxBords.d_pleine_mm = -10.0f;
  auxBords.d_vide_mm = 860.0f;
  assert(niveauCuve(400.0f, auxBords).valide);
}

// Le texte partage par la page, /niveau et les alertes de niveau.
static void test_texte_du_niveau() {
  assert(texteNiveau(NiveauCuve{true, 86.94f, 566.6f, 652.4f}) == "86.9 % (567 L / 652 L)");
  assert(texteNiveau(NiveauCuve{true, 5.0f, 32.6f, 652.0f}) == "5.0 % (33 L / 652 L)");
  assert(texteNiveau(NiveauCuve{false, 0.0f, 0.0f, 0.0f}) == "mesure impossible (calibration incohérente)");
}

int main() {
  test_texte_du_niveau();
  test_mesure_reelle_en_part_du_volume_utile();
  test_reperes_et_plafonnement();
  test_calibration_incoherente_non_valide();
  std::puts("test_niveau_cuve : OK");
  return 0;
}
