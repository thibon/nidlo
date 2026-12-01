#pragma once
// Interface "fichiers" : ce dont un module natif a besoin d'un systeme de
// fichiers plat (une seule racine). Deux versions : LittleFS sur la carte
// (fichiers_littlefs.h) et une version en memoire dans les tests natifs.
//
// Les chemins commencent toujours par "/" : c'est ce qu'exige LittleFS sur
// ESP32, et ce que verifie la version de test.

#include <functional>

class Fichiers {
 public:
  enum class Lecture { Absent, Illisible, Lu };

  virtual ~Fichiers() {}

  // Ajoute une ligne (sans "\n" : la version l'ajoute) en fin de fichier,
  // en le creant au besoin. false si le fichier n'a pas pu etre ouvert.
  virtual bool ajouterLigne(const char* chemin, const char* ligne) = 0;

  // Appelle `ligne` pour chaque ligne du fichier, dans l'ordre, sans le
  // "\n" final. Absent : pas de fichier (un jour sans mesure). Illisible :
  // le fichier existe mais ne s'ouvre pas (panne du systeme de fichiers).
  virtual Lecture lireLignes(const char* chemin, const std::function<void(const char*)>& ligne) = 0;

  // Appelle `nom` pour chaque fichier de la racine (pas les dossiers). Le
  // nom peut venir avec ou sans "/" initial selon la version du coeur
  // ESP32 : l'appelant ne doit pas s'en servir tel quel comme chemin.
  // L'appelant ne doit rien supprimer pendant le parcours.
  virtual void lister(const std::function<void(const char*)>& nom) = 0;

  virtual bool supprimer(const char* chemin) = 0;
};
