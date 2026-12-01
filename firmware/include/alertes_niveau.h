#pragma once
// Alertes de niveau de la cuve tampon : alerte basse, palier critique,
// palier a sec et annonce de retablissement (docs/adr/0007, 0009, 0011 ;
// vocabulaire dans CONTEXT.md).
//
// Ce module decide QUAND une alerte part et ecrit son texte. L'appelant ne
// fait que journaliser chaque avis rendu et l'envoyer au proprietaire et aux
// chats autorises (docs/adr/0008 : toutes les alertes de niveau vont a
// tous). Sans dependance Arduino, teste nativement -- voir
// ../test_native/test_alertes_niveau.cpp.

#include <cstdint>
#include <string>
#include <vector>

#include "niveau_cuve.h"

// Consignes saisies par le proprietaire. Le module ne les stocke pas : il
// les recoit a chaque appel. Les replis par defaut n'alertent jamais
// (aucun niveau reel ne peut atteindre 101 ni descendre sous -1).
struct ConsignesNiveau {
  float seuil_bas_pct = 101.0f;
  // Bord haut de la bande morte : rearme l'alerte basse et declenche
  // l'annonce de retablissement. Une consigne inexploitable (pas au-dessus
  // du seuil bas, ou au-dessus de 100) est remplacee par une marge.
  float seuil_retablissement_pct = 101.0f;
  // Palier critique : -1 = desactive ; ignore s'il n'est pas strictement
  // sous le seuil bas (ce ne serait plus une escalade).
  float seuil_critique_pct = -1.0f;
  // Rappel maximal pendant un episode qui ne se referme pas. 0 = aucun.
  uint32_t rappel_max_s = 0;
};

// Memoire du module : ce qui doit survivre d'un appel a l'autre ET d'un
// redemarrage a l'autre (l'appelant la persiste en NVS, docs/adr/0007).
// Un redemarrage reprend l'episode en cours, il ne le rejoue pas.
struct EtatAlertesNiveau {
  bool bas_notifie = false;
  uint32_t bas_derniere_alerte_epoch_s = 0;     // 0 = jamais ; sert au rappel
  bool retabli_notifie = false;
  // Un episode bas est ouvert entre la premiere alerte basse (ou critique, ou
  // a sec) et l'annonce de retablissement qui le cloture. Sans lui, une cuve
  // simplement trouvee haute au demarrage annoncerait la fin d'un episode
  // qui n'a jamais commence (ticket #18).
  bool episode_ouvert = false;
  bool critique_notifie = false;
  uint32_t critique_derniere_alerte_epoch_s = 0;
  bool a_sec_notifie = false;
  uint32_t a_sec_derniere_alerte_epoch_s = 0;

  bool operator==(const EtatAlertesNiveau& autre) const;
};

// Avance d'une mesure et rend les avis a envoyer, dans l'ordre : alerte
// basse, palier critique, palier a sec, retablissement. Le plus souvent la
// liste est vide ; elle peut en contenir plusieurs (un demarrage a 0 %
// declenche l'alerte basse, le palier critique et le palier a sec).
//
// mesureFiable : false si le capteur est muet. Une calibration incoherente
// (niveau.valide == false) compte de la meme facon : une mesure non fiable
// ne juge jamais, et ne dit surtout pas "plus d'eau" (docs/adr/0011).
//
// maintenantEpochS : 0 tant que l'horloge n'est pas synchronisee ; le
// rappel maximal est alors ignore plutot que juge sur une base fausse.
std::vector<std::string> avancerAlertesNiveau(const NiveauCuve& niveau, bool mesureFiable,
                                              const ConsignesNiveau& consignes,
                                              uint32_t maintenantEpochS,
                                              EtatAlertesNiveau& etat);

// Ce que le module applique reellement pour ces consignes. Seule source des
// seuils effectifs et des libelles : la page, `etat`, /api, le graphe, le
// journal de demarrage et les reponses des commandes s'en servent tous, pour
// ne jamais afficher une consigne que le module n'utilise pas.
struct DescriptionAlertesNiveau {
  float rearmement_pct;  // bord haut de la bande reellement applique
  bool critique_actif;   // le palier critique peut-il sonner ?
  // "alerte bas ≤ 50 %, palier critique ≤ 30 %, réarmement ≥ 60 % (réglage
  // 60 %), rappel désactivé"
  std::string resume;
  // Une phrase par consigne inexploitable, vide si tout est coherent.
  std::vector<std::string> incoherences;
};

DescriptionAlertesNiveau decrireAlertesNiveau(const ConsignesNiveau& consignes);
