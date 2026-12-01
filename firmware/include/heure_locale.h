#pragma once
// Heure locale : Antilles (Guadeloupe, Martinique), AST (UTC-4), sans heure
// d'ete. A changer pour un autre fuseau.
// Une seule valeur, partagee par configTime() (main.cpp) et par les modules
// natifs qui ont besoin du jour local sans dependre du fuseau de la machine
// qui les execute (serie_niveau.cpp).
constexpr long DECALAGE_HEURE_LOCALE_S = -4L * 3600;
