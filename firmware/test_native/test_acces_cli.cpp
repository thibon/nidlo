// Suite de tests native (hote) pour le filtre des requetes /cli, sans carte
// ESP32 requise. Voir lancer.sh pour la compilation.

#include <cassert>
#include <cstdio>

#include "acces_cli.h"

static const char* NOM = "nidlo";
static const char* IP = "192.168.1.50";

static bool autorisee(const char* hote, const char* origine) {
  return requeteCliAutorisee(hote, origine, NOM, IP);
}

// curl, un script : pas d'en-tete Origin, le boitier appele par son nom ou
// son adresse.
static void test_outil_en_ligne_de_commande() {
  assert(autorisee("nidlo.local", ""));
  assert(autorisee("192.168.1.50", ""));
  assert(autorisee("nidlo", ""));
}

// Le formulaire de /commande, servi par le boitier lui-meme.
static void test_formulaire_du_boitier() {
  assert(autorisee("nidlo.local", "http://nidlo.local"));
  assert(autorisee("192.168.1.50", "http://192.168.1.50"));
  assert(autorisee("NIDLO.local", "http://nidlo.LOCAL"));
  assert(autorisee("nidlo.local:80", "http://nidlo.local"));
  assert(autorisee("nidlo.local.", "http://nidlo.local."));
}

// Une page d'un autre site, ouverte sur un ordinateur de la maison, qui
// poste vers le boitier.
static void test_page_d_un_autre_site() {
  assert(!autorisee("nidlo.local", "https://exemple.com"));
  assert(!autorisee("192.168.1.50", "http://exemple.com"));
  assert(!autorisee("nidlo.local", "null"));
  assert(!autorisee("nidlo.local", "http://192.168.1.50"));
}

// Rebinding DNS : un nom d'un autre site qui pointe vers le boitier. Le
// navigateur envoie alors ce nom dans Host, et la meme origine.
static void test_nom_d_un_autre_site() {
  assert(!autorisee("piege.exemple.com", "http://piege.exemple.com"));
  assert(!autorisee("piege.exemple.com", ""));
  assert(!autorisee("nidlo.exemple.com", "http://nidlo.exemple.com"));
  assert(!autorisee("", ""));
}

// Le nom reseau peut etre change par la commande "nom".
static void test_nom_reseau_modifie() {
  assert(requeteCliAutorisee("cuve-maison.local", "http://cuve-maison.local", "cuve-maison", IP));
  assert(!requeteCliAutorisee("nidlo.local", "", "cuve-maison", IP));
}

int main() {
  test_outil_en_ligne_de_commande();
  test_formulaire_du_boitier();
  test_page_d_un_autre_site();
  test_nom_d_un_autre_site();
  test_nom_reseau_modifie();
  std::puts("test_acces_cli : OK");
  return 0;
}
