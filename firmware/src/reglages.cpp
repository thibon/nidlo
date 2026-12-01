#include "reglages.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "texte_nombre.h"

// ---------------------------------------------------------------------
// Lignes de table
// ---------------------------------------------------------------------

static Reglage base(const char* commande, const char* cle, Reglage::Type type, const char* libelle) {
  Reglage r;
  r.commande = commande;
  r.cle = cle;
  r.type = type;
  r.libelle = libelle;
  return r;
}

Reglage Reglage::nombre(const char* commande, const char* cle, float* valeur, float repli,
                        const char* unite, const char* libelle, int decimales) {
  Reglage r = base(commande, cle, Type::Nombre, libelle);
  r.nombreValeur = valeur;
  r.nombreRepli = repli;
  r.unite = unite;
  r.decimales = decimales;
  return r;
}

Reglage Reglage::entier(const char* commande, const char* cle, uint32_t* valeur, uint32_t repli,
                        const char* unite, const char* libelle, uint32_t facteur) {
  Reglage r = base(commande, cle, Type::Entier, libelle);
  r.entierValeur = valeur;
  r.entierRepli = repli;
  r.unite = unite;
  r.facteur = facteur == 0 ? 1 : facteur;
  return r;
}

Reglage Reglage::texte(const char* commande, const char* cle, std::string* valeur, const char* repli,
                       const char* libelle) {
  Reglage r = base(commande, cle, Type::Texte, libelle);
  r.texteValeur = valeur;
  r.texteRepli = repli;
  return r;
}

Reglage Reglage::booleen(const char* commande, const char* cle, bool* valeur, bool repli,
                         const char* libelle) {
  Reglage r = base(commande, cle, Type::Booleen, libelle);
  r.booleenValeur = valeur;
  r.booleenRepli = repli;
  return r;
}

Reglage Reglage::adresse(const char* commande, const char* cle, std::string* valeur, const char* repli,
                         const char* libelle) {
  Reglage r = base(commande, cle, Type::AdresseIPv4, libelle);
  r.texteValeur = valeur;
  r.texteRepli = repli;
  return r;
}

Reglage& Reglage::dansGroupe(GroupeReglage g) { groupe = g; return *this; }
Reglage& Reglage::secret() { estSecret = true; return *this; }
Reglage& Reglage::avecNote(const char* n) { note = n; return *this; }
Reglage& Reglage::avecReponse(std::function<std::string()> f) { reponse = f; return *this; }

// ---------------------------------------------------------------------
// Lecture des arguments
// ---------------------------------------------------------------------

namespace {

// Tout l'argument doit etre un nombre : "45", "-1", "12.5". "abc", "45%"
// ou un argument vide sont refuses -- jadis lus comme 0 en silence.
bool lireNombre(const std::string& texte, float& valeur) {
  if (texte.empty()) return false;
  const char* debut = texte.c_str();
  char* fin = nullptr;
  float v = strtof(debut, &fin);
  if (fin == debut || *fin != '\0') return false;
  if (!std::isfinite(v)) return false;
  valeur = v;
  return true;
}

// Un entier positif, chiffres seulement : ni signe, ni virgule.
bool lireEntier(const std::string& texte, uint32_t& valeur) {
  if (texte.empty() || texte.size() > 10) return false;
  for (char c : texte) {
    if (c < '0' || c > '9') return false;
  }
  unsigned long long v = strtoull(texte.c_str(), nullptr, 10);
  if (v > UINT32_MAX) return false;
  valeur = (uint32_t)v;
  return true;
}

// "a.b.c.d", quatre nombres de 0 a 255, rien d'autre.
bool adresseValide(const std::string& texte) {
  int octets = 0;
  size_t i = 0;
  while (i <= texte.size()) {
    size_t j = i;
    while (j < texte.size() && texte[j] >= '0' && texte[j] <= '9') j++;
    if (j == i || j - i > 3) return false;
    if (atoi(texte.substr(i, j - i).c_str()) > 255) return false;
    octets++;
    if (j == texte.size()) break;
    if (texte[j] != '.') return false;
    i = j + 1;
  }
  return octets == 4;
}

std::string avecUnite(const std::string& valeur, const char* unite) {
  return (unite && unite[0]) ? valeur + " " + unite : valeur;
}

}  // namespace

// ---------------------------------------------------------------------
// Reglages
// ---------------------------------------------------------------------

Reglages::Reglages(Stockage& stockage, std::vector<Reglage> table) : stockage_(stockage), table_(table) {}

void Reglages::lire(const Reglage& r) {
  switch (r.type) {
    case Reglage::Type::Nombre: *r.nombreValeur = stockage_.lireNombre(r.cle, r.nombreRepli); break;
    case Reglage::Type::Entier: *r.entierValeur = stockage_.lireEntier(r.cle, r.entierRepli); break;
    case Reglage::Type::Texte:
    case Reglage::Type::AdresseIPv4: *r.texteValeur = stockage_.lireTexte(r.cle, r.texteRepli); break;
    case Reglage::Type::Booleen: *r.booleenValeur = stockage_.lireBooleen(r.cle, r.booleenRepli); break;
  }
}

void Reglages::charger() {
  for (const Reglage& r : table_) lire(r);
}

void Reglages::effacerGroupe(GroupeReglage groupe) {
  for (const Reglage& r : table_) {
    if (r.groupe != groupe) continue;
    stockage_.effacer(r.cle);
    lire(r);
  }
}

static std::string attendu(const Reglage& r) {
  switch (r.type) {
    case Reglage::Type::Nombre:
    case Reglage::Type::Entier:
      if (r.unite && r.unite[0]) return std::string("<") + r.unite + ">";
      return r.type == Reglage::Type::Nombre ? "<nombre>" : "<entier>";
    case Reglage::Type::Texte: return "<texte>";
    case Reglage::Type::Booleen: return "<0|1>";
    case Reglage::Type::AdresseIPv4: return "<a.b.c.d>";
  }
  return "";
}

static std::string refus(const Reglage& r, const std::string& attente) {
  return std::string(r.commande) + " : " + attente + ". Rien n'est enregistré.";
}

bool Reglages::appliquer(const std::string& commande, const std::string& argument, std::string& reponse) {
  for (const Reglage& r : table_) {
    if (commande != r.commande) continue;

    std::string valeur; // telle qu'affichee dans la reponse
    switch (r.type) {
      case Reglage::Type::Nombre: {
        float v;
        if (!lireNombre(argument, v)) {
          reponse = refus(r, "nombre attendu, " + attendu(r));
          return true;
        }
        *r.nombreValeur = v;
        stockage_.ecrireNombre(r.cle, v);
        valeur = avecUnite(texteNombre(v, r.decimales), r.unite);
        break;
      }
      case Reglage::Type::Entier: {
        uint32_t v;
        if (!lireEntier(argument, v) || v > UINT32_MAX / r.facteur) {
          reponse = refus(r, "entier positif attendu, " + attendu(r));
          return true;
        }
        *r.entierValeur = v * r.facteur;
        stockage_.ecrireEntier(r.cle, *r.entierValeur);
        valeur = avecUnite(texteNombre((float)v, 0), r.unite);
        break;
      }
      case Reglage::Type::Texte:
        *r.texteValeur = argument;
        stockage_.ecrireTexte(r.cle, argument);
        valeur = argument;
        break;
      case Reglage::Type::AdresseIPv4:
        if (!adresseValide(argument)) {
          reponse = refus(r, "adresse attendue, " + attendu(r));
          return true;
        }
        *r.texteValeur = argument;
        stockage_.ecrireTexte(r.cle, argument);
        valeur = argument;
        break;
      case Reglage::Type::Booleen:
        if (argument != "0" && argument != "1") {
          reponse = refus(r, "0 ou 1 attendu");
          return true;
        }
        *r.booleenValeur = argument == "1";
        stockage_.ecrireBooleen(r.cle, *r.booleenValeur);
        valeur = *r.booleenValeur ? "activé" : "désactivé";
        break;
    }

    if (r.reponse) {
      reponse = r.reponse();
    } else if (r.estSecret) {
      reponse = std::string(r.libelle) + " enregistré";
    } else {
      reponse = std::string(r.libelle) + " = " + valeur;
    }
    if (r.note) reponse += std::string(" (") + r.note + ")";
    return true;
  }
  return false;
}

std::string Reglages::aide() const {
  std::string texte;
  for (const Reglage& r : table_) {
    if (!texte.empty()) texte += " ";
    texte += std::string(r.commande) + " " + attendu(r);
  }
  return texte;
}
