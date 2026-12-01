// Suite de tests native (hote) des alertes de niveau (alertes_niveau.h),
// sans carte ESP32 requise.
//
// Compiler et executer -- voir lancer.sh pour l'ajustement de sysroot
// sur le mac de l'auteur :
//   GOOD=/Library/Developer/CommandLineTools/SDKs/MacOSX26.2.sdk/usr/include/c++/v1
//   clang++ -std=c++17 -isystem "$GOOD" -I../include ../src/alertes_niveau.cpp ../src/niveau_cuve.cpp test_alertes_niveau.cpp -o /tmp/test_alertes_niveau && /tmp/test_alertes_niveau
// Sur un hote Linux :
//   g++ -std=c++17 -I../include ../src/alertes_niveau.cpp ../src/niveau_cuve.cpp test_alertes_niveau.cpp -o /tmp/test_alertes_niveau && /tmp/test_alertes_niveau
//
// Les tests passent par la seule interface du module : une suite de mesures
// en entree, les avis rendus en sortie. Ils comptent les avis par palier et
// verifient leur texte.

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

#include "alertes_niveau.h"

static const float VOLUME_UTILE_L = 652.0f;

static bool commencePar(const std::string& texte, const char* debut) {
  return texte.rfind(debut, 0) == 0;
}

// Rejoue une suite de mesures et compte les avis envoyes, palier par palier.
struct Banc {
  ConsignesNiveau consignes;
  EtatAlertesNiveau etat;
  uint32_t epoch = 0;
  bool fiable = true;
  bool calibrationValide = true;
  std::vector<std::string> avis; // ceux de la derniere mesure
  int bas = 0, critique = 0, aSec = 0, retabli = 0;

  Banc() {
    consignes.seuil_bas_pct = 50;
    consignes.seuil_retablissement_pct = 60;
  }

  void mesure(float pct) {
    NiveauCuve n{calibrationValide, pct, pct * VOLUME_UTILE_L / 100.0f, VOLUME_UTILE_L};
    avis = avancerAlertesNiveau(n, fiable, consignes, epoch, etat);
    for (const std::string& a : avis) {
      if (commencePar(a, "Niveau cuve bas")) bas++;
      else if (commencePar(a, "Niveau cuve CRITIQUE")) critique++;
      else if (commencePar(a, "⚠️⚠️ Plus d'eau")) aSec++;
      else if (commencePar(a, "Niveau cuve retabli")) retabli++;
      else assert(false && "avis inconnu");
    }
  }
};

// ---------------------------------------------------------------------
// Textes (ticket #18 : le message cite le seuil reellement applique)
// ---------------------------------------------------------------------

static void test_textes_des_quatre_avis() {
  Banc b;
  b.consignes.seuil_critique_pct = 30;

  b.mesure(42);
  assert(b.avis.size() == 1);
  assert(b.avis[0] == "Niveau cuve bas : 42.0 % (274 L / 652 L), sous le seuil de 50 %.");

  b.mesure(25);
  assert(b.avis.size() == 1);
  assert(b.avis[0] == "Niveau cuve CRITIQUE : 25.0 % (163 L / 652 L), sous le seuil critique de 30 %.");

  b.mesure(0);
  assert(b.avis.size() == 1);
  assert(b.avis[0] ==
         "⚠️⚠️ Plus d'eau, merci de couper le robinet de la cuve pour éviter que la pompe se désamorce. ⚠️⚠️");

  b.mesure(61);
  assert(b.avis.size() == 1);
  assert(b.avis[0] ==
         "Niveau cuve retabli : 61.0 % (398 L / 652 L), remonte au-dessus de 60 % : l'episode de niveau bas est clos.");
}

static void test_le_retablissement_cite_le_rearmement_applique_pas_la_consigne() {
  // La consigne d'avant le #15 (30 sous 50) : le moteur rearme a 60 %, le
  // message affichait "30 %".
  Banc b;
  b.consignes.seuil_retablissement_pct = 30;
  b.mesure(45);
  b.mesure(61);
  assert(b.retabli == 1);
  assert(b.avis[0].find("remonte au-dessus de 60 %") != std::string::npos);
}

static void test_ordre_des_avis_sur_une_meme_mesure() {
  // Demarrage sur une cuve deja a sec : les trois alertes basses partent
  // ensemble, de la moins grave a la plus grave.
  Banc b;
  b.consignes.seuil_critique_pct = 30;
  b.mesure(0);
  assert(b.avis.size() == 3);
  assert(commencePar(b.avis[0], "Niveau cuve bas"));
  assert(commencePar(b.avis[1], "Niveau cuve CRITIQUE"));
  assert(commencePar(b.avis[2], "⚠️⚠️ Plus d'eau"));
}

// ---------------------------------------------------------------------
// Alerte basse et bande morte (tickets #14, #15)
// ---------------------------------------------------------------------

static void test_alerte_niveau_bas_une_fois_par_episode() {
  Banc b;
  b.mesure(80); // au-dessus, rien ne se passe
  assert(b.bas == 0);
  b.mesure(45); // passe sous le seuil : declenchement
  assert(b.bas == 1);
  b.mesure(40); // reste sous le seuil : pas de re-declenchement
  assert(b.bas == 1);
  b.mesure(60); // remonte au seuil de retablissement : rearmement
  assert(b.bas == 1);
  b.mesure(45); // redescend : nouvel episode
  assert(b.bas == 2);
}

static void test_alerte_niveau_bas_ne_se_rearme_pas_tant_que_le_niveau_reste_dans_la_bande() {
  // Le defaut corrige au ticket #15 : la cuve vit autour du seuil bas, et
  // chaque passage re-declenchait -- un message par heure.
  Banc b;
  b.mesure(45);
  assert(b.bas == 1);

  float oscillations[] = {48, 52, 49, 54, 47, 51, 50, 49.5f, 55, 59};
  for (float pct : oscillations) {
    b.mesure(pct);
    assert(b.bas == 1);      // aucun nouveau message pendant l'oscillation
    assert(b.retabli == 0);  // ni annonce prematuree de retablissement
  }

  b.mesure(61); // franchement remonte : annonce, et rearmement
  assert(b.retabli == 1);
  assert(b.bas == 1);

  b.mesure(45); // la seulement, un nouvel episode -- et un seul message
  assert(b.bas == 2);
}

static void test_alerte_retablissement_une_fois_par_episode() {
  Banc b;
  b.consignes.seuil_bas_pct = 20;
  b.consignes.seuil_retablissement_pct = 30;

  b.mesure(10); // sous le seuil bas : alerte basse, rien a annoncer encore
  assert(b.retabli == 0);
  b.mesure(35); // franchit le seuil de retablissement : declenchement
  assert(b.retabli == 1);
  b.mesure(40); // reste au-dessus : pas de re-declenchement
  assert(b.retabli == 1);
  b.mesure(25); // redescend DANS la bande : ni annonce ni rearmement
  assert(b.retabli == 1);
  b.mesure(15); // franchit le seuil bas : rearmement, nouvel episode
  assert(b.retabli == 1);
  b.mesure(35); // remonte a nouveau : nouvelle cloture
  assert(b.retabli == 2);
}

static void test_les_deux_alertes_ne_partent_jamais_sur_la_meme_mesure() {
  Banc b;
  b.mesure(20); // sous les deux consignes : l'alerte basse seule part
  assert(b.bas == 1 && b.retabli == 0);
  b.mesure(55); // dans la bande : rien ne part
  assert(b.bas == 1 && b.retabli == 0);
  b.mesure(65); // au-dessus de la bande : l'annonce de retablissement seule
  assert(b.bas == 1 && b.retabli == 1);
  b.mesure(45); // et de nouveau l'alerte basse, une fois, apres rearmement
  assert(b.bas == 2 && b.retabli == 1);
}

static void test_rearmement_avec_config_incoherente_ou_absente() {
  // Le repli 101 (jamais renseigne) et la config inversee (30 sous 50)
  // donnent tous deux une bande -- jamais un rearmement au seuil qui sonne.
  ConsignesNiveau c;
  c.seuil_bas_pct = 50;
  c.seuil_retablissement_pct = 101;
  assert(decrireAlertesNiveau(c).rearmement_pct == 60);
  c.seuil_retablissement_pct = 30;
  assert(decrireAlertesNiveau(c).rearmement_pct == 60);
  c.seuil_retablissement_pct = 50; // consignes confondues : meme repli
  assert(decrireAlertesNiveau(c).rearmement_pct == 60);
  c.seuil_retablissement_pct = 60; // config coherente : appliquee telle quelle
  assert(decrireAlertesNiveau(c).rearmement_pct == 60);

  Banc b;
  b.consignes.seuil_retablissement_pct = 30;
  b.mesure(45);
  assert(b.bas == 1);
  b.mesure(52); // repasse au-dessus du seuil bas : RIEN
  assert(b.bas == 1);
  b.mesure(45); // et redescend : toujours rien
  assert(b.bas == 1);
}

static void test_rearmement_plafonne_a_100_si_seuil_bas_eleve() {
  // Le niveau de cuve plafonne a 100 : un repli a 105 ne serait jamais
  // atteint, et l'alerte resterait armee pour toujours.
  ConsignesNiveau c;
  c.seuil_bas_pct = 95;
  c.seuil_retablissement_pct = 101;
  assert(decrireAlertesNiveau(c).rearmement_pct == 100);
  c.seuil_retablissement_pct = 30;
  assert(decrireAlertesNiveau(c).rearmement_pct == 100);
  c.seuil_retablissement_pct = 96;
  assert(decrireAlertesNiveau(c).rearmement_pct == 96);

  Banc b;
  b.consignes.seuil_bas_pct = 95;
  b.consignes.seuil_retablissement_pct = 101;
  b.mesure(90);
  assert(b.bas == 1);
  b.mesure(100); // plafond du niveau de cuve : doit rearmer
  assert(b.retabli == 1);
  b.mesure(90);
  assert(b.bas == 2);
}

// ---------------------------------------------------------------------
// Episode bas (ticket #18) et redemarrage (ADR 0007)
// ---------------------------------------------------------------------

static void test_pas_d_annonce_de_retablissement_sans_episode_bas() {
  Banc b;
  // La carte demarre (ou vient d'etre flashee) avec une cuve a 60 % : rien
  // a retablir.
  b.mesure(60.1f);
  assert(b.bas == 0 && b.retabli == 0);
  b.mesure(75);
  assert(b.retabli == 0);

  b.mesure(45); // un vrai episode bas ouvre le droit a UNE cloture
  assert(b.bas == 1);
  assert(b.etat.episode_ouvert);
  b.mesure(61);
  assert(b.retabli == 1);
  assert(!b.etat.episode_ouvert);
  b.mesure(70); // reste haut : pas de seconde cloture
  assert(b.retabli == 1);

  b.mesure(45);
  b.mesure(61);
  assert(b.bas == 2 && b.retabli == 2);
}

static void test_episode_bas_ouvert_repris_apres_redemarrage() {
  Banc b; // etat tel que l'appelant le recharge de la NVS
  b.etat.bas_notifie = true;
  b.etat.episode_ouvert = true;

  b.mesure(61);
  assert(b.bas == 0);      // pas de nouvel envoi cote bas
  assert(b.retabli == 1);  // mais la cloture de l'episode part bien
  assert(!b.etat.episode_ouvert);
  b.mesure(61);
  assert(b.retabli == 1);  // une seule fois
}

static void test_alerte_basse_en_cours_pas_rejouee_apres_redemarrage() {
  Banc b;
  b.etat.bas_notifie = true;
  b.etat.episode_ouvert = true;
  b.mesure(45);
  assert(b.avis.empty());
}

// ---------------------------------------------------------------------
// Mesure non fiable : capteur muet ou calibration incoherente (ADR 0011)
// ---------------------------------------------------------------------

static void test_aucun_avis_si_capteur_muet() {
  Banc b;
  b.consignes.seuil_critique_pct = 30;
  b.fiable = false;
  b.mesure(0);
  b.mesure(10);
  b.mesure(80);
  assert(b.bas == 0 && b.critique == 0 && b.aSec == 0 && b.retabli == 0);
}

static void test_aucun_avis_si_calibration_incoherente() {
  // niveauCuve() rend 0 % sur une calibration incoherente : surtout pas
  // "plus d'eau".
  Banc b;
  b.calibrationValide = false;
  b.mesure(0);
  assert(b.avis.empty());
}

// ---------------------------------------------------------------------
// Palier critique (ticket #19)
// ---------------------------------------------------------------------

static void test_alerte_critique_parle_meme_si_l_alerte_basse_deja_partie() {
  // Le cas rapporte : 45 % -> 55 % -> 20 % sans un mot.
  Banc b;
  b.consignes.seuil_critique_pct = 30;

  b.mesure(45);
  assert(b.bas == 1);
  b.mesure(55); // remonte DANS la bande : l'alerte basse reste latchee
  assert(b.bas == 1 && b.critique == 0);
  b.mesure(28); // franchit le palier critique : l'escalade parle
  assert(b.critique == 1 && b.bas == 1);
  b.mesure(10); // continue de descendre : un seul message par episode
  assert(b.critique == 1);

  // Retour au-dessus du seuil bas : rearmement du palier critique (et non au
  // rearmement de l'alerte basse, qui demanderait 60 %).
  b.mesure(55);
  assert(!b.etat.critique_notifie);
  b.mesure(28);
  assert(b.critique == 2);

  // La remontee franche cloture l'episode, une seule fois, pour les deux.
  b.mesure(65);
  assert(b.retabli == 1);
  assert(!b.etat.episode_ouvert);
}

static void test_alerte_critique_ignoree_si_seuil_non_renseigne_ou_incoherent() {
  Banc b; // -1 par defaut : non renseigne
  b.mesure(5);
  assert(b.critique == 0);

  Banc b2; // au-dessus du seuil bas : ce ne serait plus une escalade
  b2.consignes.seuil_critique_pct = 60;
  b2.mesure(5);
  assert(b2.critique == 0);

  Banc b3; // egal au seuil bas : n'apporte rien non plus
  b3.consignes.seuil_critique_pct = 50;
  b3.mesure(20);
  assert(b3.critique == 0);
}

// ---------------------------------------------------------------------
// Rappel maximal
// ---------------------------------------------------------------------

static void test_rappel_max_une_fois_par_intervalle() {
  Banc b;
  b.consignes.rappel_max_s = 6UL * 3600;
  b.epoch = 2000000000UL;

  b.mesure(45); // premiere alerte de l'episode
  assert(b.bas == 1);
  b.epoch += 3600; // une heure plus tard : rien
  b.mesure(45);
  assert(b.bas == 1);
  b.epoch = 2000000000UL + 6UL * 3600; // delai atteint : rappel explicite
  b.mesure(45);
  assert(b.bas == 2);
  b.epoch += 6UL * 3600; // six heures plus tard : second rappel
  b.mesure(45);
  assert(b.bas == 3);

  b.mesure(65); // retablissement : rearmement
  assert(b.retabli == 1);
  b.epoch += 60;
  b.mesure(45); // nouvel episode : le delai repart de zero
  assert(b.bas == 4);
  b.epoch += 3600;
  b.mesure(45);
  assert(b.bas == 4);
}

static void test_pas_de_rappel_sans_horloge_synchronisee() {
  Banc b;
  b.consignes.rappel_max_s = 3600;
  b.epoch = 0; // NTP pas encore pret
  for (int i = 0; i < 10; i++) b.mesure(45);
  assert(b.bas == 1);
  assert(b.etat.bas_derniere_alerte_epoch_s == 0);
}

static void test_rappel_de_l_alerte_critique() {
  Banc b;
  b.consignes.seuil_critique_pct = 30;
  b.consignes.rappel_max_s = 6UL * 3600;
  b.epoch = 2000000000UL;

  b.mesure(25);
  assert(b.critique == 1);
  b.epoch += 3600;
  b.mesure(25);
  assert(b.critique == 1);
  b.epoch = 2000000000UL + 6UL * 3600;
  b.mesure(25);
  assert(b.critique == 2);
  assert(b.etat.critique_derniere_alerte_epoch_s == b.epoch);

  b.epoch = 0; // horloge perdue : aucun rappel sur une base fausse
  b.mesure(25);
  assert(b.critique == 2);
}

// ---------------------------------------------------------------------
// Palier a sec (ADR 0011)
// ---------------------------------------------------------------------

static void test_alerte_a_sec_une_fois_par_episode() {
  Banc b;
  b.consignes.seuil_critique_pct = 30;

  b.mesure(3); // tres bas, mais pas encore a sec
  assert(b.aSec == 0);
  b.mesure(0); // repere vide atteint
  assert(b.aSec == 1);
  assert(b.etat.episode_ouvert);
  b.mesure(0); // reste a sec : pas de second message
  assert(b.aSec == 1);

  b.mesure(20); // remonte, mais reste sous le seuil bas : pas de rearmement
  b.mesure(0);
  assert(b.aSec == 1);

  b.mesure(55); // au-dessus du seuil bas : rearme
  assert(!b.etat.a_sec_notifie);
  b.mesure(0); // nouvel assechement : nouveau message
  assert(b.aSec == 2);
}

static void test_rappel_de_l_alerte_a_sec() {
  Banc b;
  b.consignes.rappel_max_s = 6UL * 3600;
  b.epoch = 2000000000UL;

  b.mesure(0);
  assert(b.aSec == 1);
  b.epoch += 3600;
  b.mesure(0);
  assert(b.aSec == 1);
  b.epoch = 2000000000UL + 6UL * 3600;
  b.mesure(0);
  assert(b.aSec == 2);
}

static void test_alerte_a_sec_ne_boucle_pas_si_seuil_bas_negatif() {
  // A 0 %, "au-dessus du seuil bas" serait vrai a chaque mesure et
  // rearmerait l'alerte qu'on vient d'envoyer, a tous les chats.
  Banc b;
  b.consignes.seuil_bas_pct = -5;
  for (int i = 0; i < 5; i++) b.mesure(0);
  assert(b.aSec == 1);
}

// ---------------------------------------------------------------------
// decrireAlertesNiveau() : seuils appliques et libelles partages
// ---------------------------------------------------------------------

static void test_description_d_une_config_coherente() {
  ConsignesNiveau c;
  c.seuil_bas_pct = 50;
  c.seuil_retablissement_pct = 60;
  c.seuil_critique_pct = 30;
  DescriptionAlertesNiveau d = decrireAlertesNiveau(c);
  assert(d.critique_actif);
  assert(d.incoherences.empty());
  assert(d.resume ==
         "alerte bas ≤ 50 %, palier critique ≤ 30 %, réarmement ≥ 60 % (réglage 60 %), rappel désactivé");

  c.rappel_max_s = 6UL * 3600;
  c.seuil_critique_pct = 5; // un seul chiffre : pas d'espace de remplissage
  assert(decrireAlertesNiveau(c).resume ==
         "alerte bas ≤ 50 %, palier critique ≤ 5 %, réarmement ≥ 60 % (réglage 60 %), rappel 6 h");
}

static void test_description_des_consignes_inexploitables() {
  ConsignesNiveau c;
  c.seuil_bas_pct = 50;
  c.seuil_retablissement_pct = 30;
  c.seuil_critique_pct = 60;
  DescriptionAlertesNiveau d = decrireAlertesNiveau(c);
  assert(!d.critique_actif);
  assert(d.resume ==
         "alerte bas ≤ 50 %, palier critique 60 % (ignoré : pas sous le seuil bas), "
         "réarmement ≥ 60 % (réglage 30 % ignoré (pas au-dessus du seuil bas)), rappel désactivé");
  assert(d.incoherences.size() == 2);
  assert(d.incoherences[0] == "Palier critique 60 % ignoré : il doit rester sous le seuil bas 50 %.");
  assert(d.incoherences[1] ==
         "Config niveau incohérente : réglage de rétablissement 30 % ignoré (pas au-dessus du seuil bas 50 %), "
         "réarmement effectif à 60 %.");

  // Les replis par defaut (101 et -1) : la raison dite doit etre la bonne.
  DescriptionAlertesNiveau r = decrireAlertesNiveau(ConsignesNiveau{});
  assert(!r.critique_actif);
  assert(r.incoherences.size() == 2);
  assert(r.incoherences[0] == "Palier critique désactivé (seuilcrit négatif).");
  assert(r.resume.find("palier critique désactivé") != std::string::npos);
  assert(r.resume.find("réglage 101 % ignoré (au-dessus de 100 %)") != std::string::npos);
}

static void test_egalite_des_etats() {
  // L'appelant n'ecrit en NVS que sur changement : la comparaison doit voir
  // chaque champ.
  EtatAlertesNiveau a, b;
  assert(a == b);
  b.a_sec_derniere_alerte_epoch_s = 1;
  assert(!(a == b));
  b = a;
  b.episode_ouvert = true;
  assert(!(a == b));
}

int main() {
  test_textes_des_quatre_avis();
  test_le_retablissement_cite_le_rearmement_applique_pas_la_consigne();
  test_ordre_des_avis_sur_une_meme_mesure();
  test_alerte_niveau_bas_une_fois_par_episode();
  test_alerte_niveau_bas_ne_se_rearme_pas_tant_que_le_niveau_reste_dans_la_bande();
  test_alerte_retablissement_une_fois_par_episode();
  test_les_deux_alertes_ne_partent_jamais_sur_la_meme_mesure();
  test_rearmement_avec_config_incoherente_ou_absente();
  test_rearmement_plafonne_a_100_si_seuil_bas_eleve();
  test_pas_d_annonce_de_retablissement_sans_episode_bas();
  test_episode_bas_ouvert_repris_apres_redemarrage();
  test_alerte_basse_en_cours_pas_rejouee_apres_redemarrage();
  test_aucun_avis_si_capteur_muet();
  test_aucun_avis_si_calibration_incoherente();
  test_alerte_critique_parle_meme_si_l_alerte_basse_deja_partie();
  test_alerte_critique_ignoree_si_seuil_non_renseigne_ou_incoherent();
  test_rappel_max_une_fois_par_intervalle();
  test_pas_de_rappel_sans_horloge_synchronisee();
  test_rappel_de_l_alerte_critique();
  test_alerte_a_sec_une_fois_par_episode();
  test_rappel_de_l_alerte_a_sec();
  test_alerte_a_sec_ne_boucle_pas_si_seuil_bas_negatif();
  test_description_d_une_config_coherente();
  test_description_des_consignes_inexploitables();
  test_egalite_des_etats();
  printf("OK : 25 tests passes (alertes_niveau)\n");
  return 0;
}
