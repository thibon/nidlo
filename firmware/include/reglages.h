#pragma once
// Reglages simples : une valeur que le proprietaire change par une commande
// (port serie ou /cli, docs/adr/0005), gardee en NVS, avec un repli dans
// secrets.h. Chaque reglage est decrit une seule fois, sur une ligne de
// table ; ce module en tire le chargement au demarrage, la commande, la
// reponse, l'effacement par groupe ("raz", "oublier") et l'aide.
//
// Les commandes qui font plus qu'enregistrer une valeur (plein, vide, ip,
// fenetrenuit, telegramautoriser, reboot...) restent dans main.cpp.
//
// Sans dependance Arduino, teste nativement -- voir
// ../test_native/test_reglages.cpp.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "stockage.h"

enum class GroupeReglage { Aucun, Calibration, Reseau };

// Une ligne de table. Chaque ligne pointe vers la variable qu'elle regle :
// le reste du firmware continue de lire cette variable directement.
struct Reglage {
  enum class Type { Nombre, Entier, Texte, Booleen, AdresseIPv4 };

  // Un nombre a virgule, affiche avec `decimales` chiffres apres la virgule.
  static Reglage nombre(const char* commande, const char* cle, float* valeur, float repli,
                        const char* unite, const char* libelle, int decimales = 0);
  // Un entier positif. On tape `valeur / facteur`, on stocke `valeur` : par
  // exemple des heures tapees, des secondes stockees (facteur 3600). Le
  // repli est dans l'unite stockee.
  static Reglage entier(const char* commande, const char* cle, uint32_t* valeur, uint32_t repli,
                        const char* unite, const char* libelle, uint32_t facteur = 1);
  // Un texte libre, vide accepte (un jeton vide desactive Telegram).
  static Reglage texte(const char* commande, const char* cle, std::string* valeur, const char* repli,
                       const char* libelle);
  // 0 ou 1, rien d'autre.
  static Reglage booleen(const char* commande, const char* cle, bool* valeur, bool repli,
                         const char* libelle);
  // Une adresse IPv4 "a.b.c.d", verifiee avant d'etre enregistree.
  static Reglage adresse(const char* commande, const char* cle, std::string* valeur, const char* repli,
                         const char* libelle);

  // Effacee par "raz" (Calibration) ou "oublier" (Reseau).
  Reglage& dansGroupe(GroupeReglage groupe);
  // La valeur ne sort jamais : ni dans la reponse, ni dans l'aide.
  Reglage& secret();
  // Ajoutee entre parentheses a la reponse, ex. "reboot pour appliquer".
  Reglage& avecNote(const char* note);
  // Remplace la reponse par defaut, calculee apres enregistrement.
  Reglage& avecReponse(std::function<std::string()> reponse);

  const char* commande = "";
  const char* cle = "";
  Type type = Type::Nombre;
  const char* unite = "";
  const char* libelle = "";
  int decimales = 0;
  uint32_t facteur = 1;
  GroupeReglage groupe = GroupeReglage::Aucun;
  bool estSecret = false;
  const char* note = nullptr;
  std::function<std::string()> reponse;

  float* nombreValeur = nullptr;
  float nombreRepli = 0;
  uint32_t* entierValeur = nullptr;
  uint32_t entierRepli = 0;
  std::string* texteValeur = nullptr;
  const char* texteRepli = "";
  bool* booleenValeur = nullptr;
  bool booleenRepli = false;
};

class Reglages {
 public:
  Reglages(Stockage& stockage, std::vector<Reglage> table);

  // Lit chaque reglage en NVS, ou son repli s'il n'a jamais ete regle.
  void charger();

  // Si `commande` est un reglage de la table : verifie l'argument,
  // l'enregistre s'il est valide, ecrit la reponse et rend true. Un argument
  // invalide (vide ou pas un nombre pour un nombre, autre chose que 0/1,
  // adresse mal formee) n'enregistre rien et la reponse dit ce qui est
  // attendu. Rend false si la commande n'est pas un reglage de la table.
  bool appliquer(const std::string& commande, const std::string& argument, std::string& reponse);

  // Efface de la NVS les reglages du groupe et remet leurs replis.
  void effacerGroupe(GroupeReglage groupe);

  // "dpleine <mm> dvide <mm> ... ssid <texte> ..." : une entree par reglage,
  // dans l'ordre de la table.
  std::string aide() const;

 private:
  void lire(const Reglage& r);
  Stockage& stockage_;
  std::vector<Reglage> table_;
};
