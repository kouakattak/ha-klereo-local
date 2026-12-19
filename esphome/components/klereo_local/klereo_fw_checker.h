#pragma once

#include <string>

namespace esphome {
namespace klereo_local {

static constexpr const char *KLEREO_SOFTWARE_BASE_URL = "https://connect.klereo.fr/software/";
static constexpr const char *KLEREO_WHATSNEW_URL = "https://connect.klereo.fr/software/whatsnew.html";

struct KlereoFirmwareEntry {
  bool found = false;
  std::string version;   // e.g. "2.13A"
  std::string filename;  // e.g. "MKPC213A.klr"
  std::string url;       // e.g. "https://connect.klereo.fr/software/MKPC213A.klr"
};

struct KlereoSoftwareIndex {
  bool ok = false;
  KlereoFirmwareEntry m9_mkpc;       // Kompact M9 mainboard (P119/P129, MKPCxxxx.klr)
  KlereoFirmwareEntry display_mkaf;  // Kompact display (P110-C/P120, MKAFxxxx.klr)
  std::string release_url = KLEREO_WHATSNEW_URL;
};

// Pure HTML parser (unit-testable on host and ESP32): extracts latest MKPC????.klr and MKAF????.klr
// entries from https://connect.klereo.fr/software/
KlereoSoftwareIndex parse_klereo_software_index(const std::string &html);

// Normalize "213A" or "2.13A" -> "2.13A"
std::string normalize_klereo_version(const std::string &raw);

// Compare two Klereo versions (e.g. "2.10G" vs "2.13A").
// Returns <0 if a < b, 0 if equal, >0 if a > b.
int compare_klereo_version(const std::string &a, const std::string &b);

// Fetches https://connect.klereo.fr/software/ over HTTPS on ESP32 (ESP-IDF esp_http_client + crt bundle).
// Safe to call from a background FreeRTOS task; returns false on host/non-ESP32 builds.
bool fetch_klereo_software_index(KlereoSoftwareIndex &out);

}  // namespace klereo_local
}  // namespace esphome
