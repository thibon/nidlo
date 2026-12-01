#include "alertes_niveau.h"

#include "texte_nombre.h"

bool EtatAlertesNiveau::operator==(const EtatAlertesNiveau& autre) const {
  return bas_notifie == autre.bas_notifie &&
         bas_derniere_alerte_epoch_s == autre.bas_derniere_alerte_epoch_s &&
         retabli_notifie == autre.retabli_notifie &&
         episode_ouvert == autre.episode_ouvert &&
         critique_notifie == autre.critique_notifie &&
         critique_derniere_alerte_epoch_s == autre.critique_derniere_alerte_epoch_s &&
         a_sec_notifie == autre.a_sec_notifie &&
         a_sec_derniere_alerte_epoch_s == autre.a_sec_derniere_alerte_epoch_s;
}

// ---------------------------------------------------------------------
// Consignes : ce qui est reellement applique
// ---------------------------------------------------------------------

// Marge de repli quand le seuil de retablissement n'est pas exploitable :
// sous le seuil bas (config inversee, ex. 30 sous 50) ou laisse a son repli
// defensif 101. Le pire cas doit rester une bande, jamais un rearmement au
// seuil qui vient de sonner -- c'est precisement le message par heure que
// le ticket #15 corrige.
constexpr float MARGE_REARMEMENT_PAR_DEFAUT_PCT = 10.0f;

static bool retablissementExploitable(const ConsignesNiveau& c) {
  return c.seuil_retablissement_pct > c.seuil_bas_pct && c.seuil_retablissement_pct <= 100.0f;
}

static float rearmement(const ConsignesNiveau& c) {
  if (retablissementExploitable(c)) return c.seuil_retablissement_pct;
  // Le niveau de cuve est plafonne a 100 : un repli au-dessus (seuil bas >
  // 90) ne serait jamais atteint, et l'alerte resterait armee pour toujours.
  // Le plafonner garde la bande franchissable, meme degeneree.
  float repli = c.seuil_bas_pct + MARGE_REARMEMENT_PAR_DEFAUT_PCT;
  return repli > 100.0f ? 100.0f : repli;
}

// Un seuil critique non renseigne (negatif) ou pas strictement sous le seuil
// bas ne juge pas du tout (docs/adr/0009).
static bool critiqueActif(const ConsignesNiveau& c) {
  return c.seuil_critique_pct >= 0.0f && c.seuil_critique_pct < c.seuil_bas_pct;
}

static std::string pct(float valeur) { return texteNombre(valeur, 0) + " %"; }

DescriptionAlertesNiveau decrireAlertesNiveau(const ConsignesNiveau& c) {
  DescriptionAlertesNiveau d;
  d.rearmement_pct = rearmement(c);
  d.critique_actif = critiqueActif(c);

  std::string critique;
  if (c.seuil_critique_pct < 0.0f) {
    critique = "palier critique désactivé";
    d.incoherences.push_back("Palier critique désactivé (seuilcrit négatif).");
  } else if (!d.critique_actif) {
    critique = "palier critique " + pct(c.seuil_critique_pct) + " (ignoré : pas sous le seuil bas)";
    d.incoherences.push_back("Palier critique " + pct(c.seuil_critique_pct) +
                             " ignoré : il doit rester sous le seuil bas " + pct(c.seuil_bas_pct) + ".");
  } else {
    critique = "palier critique ≤ " + pct(c.seuil_critique_pct);
  }

  // Le seuil de retablissement n'est PAS un seuil d'alerte : quand il est
  // inexploitable, c'est une marge calculee qui sert, et il faut le dire
  // plutot que d'afficher deux seuils concurrents (ticket #18).
  std::string reglage = "réglage " + pct(c.seuil_retablissement_pct);
  if (!retablissementExploitable(c)) {
    std::string raison = c.seuil_retablissement_pct > 100.0f ? "au-dessus de 100 %" : "pas au-dessus du seuil bas";
    reglage += " ignoré (" + raison + ")";
    d.incoherences.push_back("Config niveau incohérente : réglage de rétablissement " +
                             pct(c.seuil_retablissement_pct) + " ignoré (" + raison + " " +
                             pct(c.seuil_bas_pct) + "), réarmement effectif à " +
                             pct(d.rearmement_pct) + ".");
  }

  std::string rappel = c.rappel_max_s == 0 ? "désactivé" : texteNombre((float)(c.rappel_max_s / 3600), 0) + " h";

  d.resume = "alerte bas ≤ " + pct(c.seuil_bas_pct) + ", " + critique + ", réarmement ≥ " +
             pct(d.rearmement_pct) + " (" + reglage + "), rappel " + rappel;
  return d;
}

// ---------------------------------------------------------------------
// Detection
// ---------------------------------------------------------------------

// Un rappel n'a de sens qu'avec une horloge fiable : sans NTP (epoch 0), ou
// si l'heure a recule (resynchronisation), on s'abstient.
static bool rappelDu(const ConsignesNiveau& c, uint32_t maintenantEpochS, uint32_t derniereAlerteEpochS) {
  if (c.rappel_max_s == 0) return false;
  if (maintenantEpochS == 0 || derniereAlerteEpochS == 0) return false;
  if (maintenantEpochS < derniereAlerteEpochS) return false;
  return (maintenantEpochS - derniereAlerteEpochS) >= c.rappel_max_s;
}

// Une alerte edge-triggered : un message a l'entree dans le palier, puis le
// silence jusqu'au rearmement, sauf rappel maximal explicite. Toute entree
// ouvre l'episode bas, que l'annonce de retablissement cloturera.
static bool palier(bool dedans, bool rearme, const ConsignesNiveau& c, uint32_t maintenantEpochS,
                   bool& notifie, uint32_t& derniereAlerteEpochS, bool& episodeOuvert) {
  if (rearme) notifie = false;
  if (!dedans) return false;
  if (!notifie) {
    notifie = true;
    derniereAlerteEpochS = maintenantEpochS;
    episodeOuvert = true;
    return true;
  }
  if (rappelDu(c, maintenantEpochS, derniereAlerteEpochS)) {
    derniereAlerteEpochS = maintenantEpochS;
    return true;
  }
  return false;
}

std::vector<std::string> avancerAlertesNiveau(const NiveauCuve& niveau, bool mesureFiable,
                                              const ConsignesNiveau& c, uint32_t maintenantEpochS,
                                              EtatAlertesNiveau& e) {
  std::vector<std::string> avis;
  if (!mesureFiable || !niveau.valide) return avis; // une lecture non fiable ne juge jamais

  const float n = niveau.pct;
  const float rearmementPct = rearmement(c);
  const bool sousLeSeuilBas = n <= c.seuil_bas_pct;
  const bool auDessusDuRearmement = n >= rearmementPct;

  // Alerte basse (ticket #14, bande morte au #15) : seul le franchissement
  // de l'AUTRE bord de la bande la rearme. Osciller entre les deux seuils ne
  // produit donc rien.
  if (palier(sousLeSeuilBas, auDessusDuRearmement, c, maintenantEpochS, e.bas_notifie,
             e.bas_derniere_alerte_epoch_s, e.episode_ouvert)) {
    // Le message cite le seuil sur lequel la decision a ete prise (#18).
    avis.push_back("Niveau cuve bas : " + texteNiveau(niveau) + ", sous le seuil de " +
                   texteNombre(c.seuil_bas_pct, 0) + " %.");
  }

  // Annonce de retablissement : regle inverse, et elle ne cloture que ce qui
  // etait ouvert -- jamais sur une cuve simplement trouvee haute (#18).
  bool retabli = false;
  if (sousLeSeuilBas) e.retabli_notifie = false;
  if (auDessusDuRearmement && !e.retabli_notifie) {
    e.retabli_notifie = true;
    if (e.episode_ouvert) {
      e.episode_ouvert = false;
      retabli = true;
    }
  }

  // Palier critique (ticket #19) : rearme des que la cuve est revenue
  // au-dessus du seuil bas, pas au rearmement de l'alerte basse -- sinon il
  // heriterait de son silence.
  if (critiqueActif(c) &&
      palier(n <= c.seuil_critique_pct, n > c.seuil_bas_pct, c, maintenantEpochS, e.critique_notifie,
             e.critique_derniere_alerte_epoch_s, e.episode_ouvert)) {
    avis.push_back("Niveau cuve CRITIQUE : " + texteNiveau(niveau) + ", sous le seuil critique de " +
                   texteNombre(c.seuil_critique_pct, 0) + " %.");
  }

  // Palier a sec (docs/adr/0011) : 0 % = repere vide, la pompe va se
  // desamorcer. Jamais rearme tant que la cuve est a sec : un seuil bas
  // negatif rendrait sinon "au-dessus du seuil bas" vrai a 0 %, et l'alerte
  // repartirait a chaque mesure.
  const bool aSec = n <= 0.0f;
  if (palier(aSec, !aSec && n > c.seuil_bas_pct, c, maintenantEpochS, e.a_sec_notifie,
             e.a_sec_derniere_alerte_epoch_s, e.episode_ouvert)) {
    avis.push_back("⚠️⚠️ Plus d'eau, merci de couper le robinet de la cuve pour éviter que la pompe se désamorce. ⚠️⚠️");
  }

  if (retabli) {
    avis.push_back("Niveau cuve retabli : " + texteNiveau(niveau) + ", remonte au-dessus de " +
                   texteNombre(rearmementPct, 0) + " % : l'episode de niveau bas est clos.");
  }
  return avis;
}
