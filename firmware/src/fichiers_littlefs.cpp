#include "fichiers_littlefs.h"

#include <LittleFS.h>

bool FichiersLittleFS::ajouterLigne(const char* chemin, const char* ligne) {
  File f = LittleFS.open(chemin, "a");
  if (!f) return false;
  f.print(ligne);
  f.print('\n');
  f.close();
  return true;
}

Fichiers::Lecture FichiersLittleFS::lireLignes(const char* chemin,
                                              const std::function<void(const char*)>& ligne) {
  // exists() d'abord : ouvrir en lecture un fichier absent journalise une
  // erreur du coeur ESP32 a chaque appel, alors qu'un jour sans mesure est
  // un cas normal.
  if (!LittleFS.exists(chemin)) return Lecture::Absent;
  File f = LittleFS.open(chemin, "r");
  if (!f) return Lecture::Illisible;
  while (f.available()) {
    String l = f.readStringUntil('\n');
    ligne(l.c_str());
  }
  f.close();
  return Lecture::Lu;
}

void FichiersLittleFS::lister(const std::function<void(const char*)>& nom) {
  File racine = LittleFS.open("/");
  if (!racine) return;
  for (File f = racine.openNextFile(); f; f = racine.openNextFile()) {
    bool dossier = f.isDirectory();
    String n = f.name();
    f.close();
    if (!dossier) nom(n.c_str());
  }
  racine.close();
}

bool FichiersLittleFS::supprimer(const char* chemin) {
  return LittleFS.remove(chemin);
}
