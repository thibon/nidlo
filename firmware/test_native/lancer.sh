#!/usr/bin/env bash
# Compile et execute toutes les suites de tests natives (hote), sans carte
# ESP32. Utilise par la CI (.github/workflows/ci.yml) et en local :
#
#   firmware/test_native/lancer.sh
#
# Si votre compilateur ne trouve pas les headers de la libc++ (certains
# macOS), passez-les par CXXFLAGS :
#   CXXFLAGS="-isystem $(xcrun --show-sdk-path)/usr/include/c++/v1" \
#     firmware/test_native/lancer.sh
set -euo pipefail

ici="$(cd "$(dirname "$0")" && pwd)"
src="$ici/../src"
sortie="$(mktemp -d)"
trap 'rm -rf "$sortie"' EXIT

# suite -> fichiers sources du module teste
suites=(
  "test_niveau_cuve:niveau_cuve.cpp"
  "test_alertes_niveau:alertes_niveau.cpp niveau_cuve.cpp"
  "test_serie_niveau:serie_niveau.cpp"
  "test_reglages:reglages.cpp"
  "test_bot_telegram:bot_telegram.cpp"
  "test_acces_cli:acces_cli.cpp"
)

cd "$src"
for entree in "${suites[@]}"; do
  suite="${entree%%:*}"
  # shellcheck disable=SC2086
  "${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror ${CXXFLAGS:-} -I"$ici/../include" \
    ${entree#*:} "$ici/$suite.cpp" -o "$sortie/$suite"
  "$sortie/$suite"
done
