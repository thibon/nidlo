#include "acces_cli.h"

#include <cctype>

namespace {

// Minuscules, sans point final ni port 80 : "NIDLO.local.:80" -> "nidlo.local".
std::string normaliser(std::string hote) {
  for (char& c : hote) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  const std::string port = ":80";
  if (hote.size() > port.size() && hote.compare(hote.size() - port.size(), port.size(), port) == 0) {
    hote.erase(hote.size() - port.size());
  }
  if (!hote.empty() && hote.back() == '.') hote.pop_back();
  return hote;
}

}  // namespace

bool requeteCliAutorisee(const std::string& hote, const std::string& origine,
                         const std::string& nomReseau, const std::string& ip) {
  const std::string h = normaliser(hote);
  const std::string nom = normaliser(nomReseau);
  if (h.empty()) return false;
  if (h != nom && h != nom + ".local" && h != normaliser(ip)) return false;

  if (origine.empty()) return true;
  const std::string schema = "http://";
  if (origine.compare(0, schema.size(), schema) != 0) return false;
  return normaliser(origine.substr(schema.size())) == h;
}
