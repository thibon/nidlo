#pragma once
// Filtre des requetes /cli : /cli n'a pas de mot de passe (reseau de la
// maison suppose de confiance), mais il ne doit obeir qu'a une requete
// adressee au boitier lui-meme. Ce filtre bloque deux attaques menees
// depuis le navigateur d'un ordinateur de la maison :
//   - une page d'un autre site qui poste un formulaire vers le boitier :
//     le navigateur envoie alors l'origine de cette page (en-tete Origin) ;
//   - un nom d'un autre site qui pointe vers le boitier (rebinding DNS) :
//     le navigateur envoie alors ce nom dans l'en-tete Host.
// curl et les scripts n'envoient pas d'Origin : ils restent acceptes.
//
// Sans dependance Arduino, teste nativement (voir
// ../test_native/test_acces_cli.cpp).

#include <string>

// hote : en-tete Host recu ; origine : en-tete Origin ("" si absent) ;
// nomReseau : le nom mDNS du boitier, sans ".local" ; ip : son adresse.
bool requeteCliAutorisee(const std::string& hote, const std::string& origine,
                         const std::string& nomReseau, const std::string& ip);
