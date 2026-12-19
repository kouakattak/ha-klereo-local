#include "klereo_fw_checker.h"

#include <cctype>
#include <cstdlib>

#include "esphome/core/log.h"

#ifdef USE_ESP32
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#endif

namespace esphome {
namespace klereo_local {

static const char *const TAG = "klereo_local.fw";

std::string normalize_klereo_version(const std::string &raw) {
  std::string clean;
  for (char c : raw) {
    if (std::isalnum(static_cast<unsigned char>(c))) {
      clean.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
  }
  // Standard Klereo 4-char code like "213A" -> "2.13A"
  if (clean.size() == 4 && std::isdigit(static_cast<unsigned char>(clean[0])) &&
      std::isdigit(static_cast<unsigned char>(clean[1])) && std::isdigit(static_cast<unsigned char>(clean[2]))) {
    return std::string(1, clean[0]) + "." + clean.substr(1);
  }
  return raw;
}

static bool parse_version_parts(const std::string &ver, int &major, int &minor, char &letter) {
  std::string norm = normalize_klereo_version(ver);
  size_t dot = norm.find('.');
  if (dot == std::string::npos || dot == 0 || dot + 2 >= norm.size()) return false;
  major = std::atoi(norm.substr(0, dot).c_str());
  std::string rest = norm.substr(dot + 1);
  size_t pos = 0;
  while (pos < rest.size() && std::isdigit(static_cast<unsigned char>(rest[pos]))) ++pos;
  if (pos == 0) return false;
  minor = std::atoi(rest.substr(0, pos).c_str());
  letter = (pos < rest.size()) ? static_cast<char>(std::toupper(static_cast<unsigned char>(rest[pos]))) : 'A';
  return true;
}

int compare_klereo_version(const std::string &a, const std::string &b) {
  int ma = 0, mna = 0, mb = 0, mnb = 0;
  char la = 'A', lb = 'A';
  if (!parse_version_parts(a, ma, mna, la) || !parse_version_parts(b, mb, mnb, lb)) {
    if (a == b) return 0;
    return a < b ? -1 : 1;
  }
  if (ma != mb) return (ma < mb) ? -1 : 1;
  if (mna != mnb) return (mna < mnb) ? -1 : 1;
  if (la != lb) return (la < lb) ? -1 : 1;
  return 0;
}

static void scan_prefix_entries(const std::string &html, const char *prefix4, KlereoFirmwareEntry &best) {
  const size_t n = html.size();
  // Match "<PREFIX><D><D><D><A>.klr" (case-insensitive on .klr)
  for (size_t i = 0; i + 12 <= n; ++i) {
    if (std::toupper(static_cast<unsigned char>(html[i])) != prefix4[0] ||
        std::toupper(static_cast<unsigned char>(html[i + 1])) != prefix4[1] ||
        std::toupper(static_cast<unsigned char>(html[i + 2])) != prefix4[2] ||
        std::toupper(static_cast<unsigned char>(html[i + 3])) != prefix4[3]) {
      continue;
    }
    if (!std::isdigit(static_cast<unsigned char>(html[i + 4])) ||
        !std::isdigit(static_cast<unsigned char>(html[i + 5])) ||
        !std::isdigit(static_cast<unsigned char>(html[i + 6])) ||
        !std::isalpha(static_cast<unsigned char>(html[i + 7]))) {
      continue;
    }
    if (html[i + 8] != '.' || std::tolower(static_cast<unsigned char>(html[i + 9])) != 'k' ||
        std::tolower(static_cast<unsigned char>(html[i + 10])) != 'l' ||
        std::tolower(static_cast<unsigned char>(html[i + 11])) != 'r') {
      continue;
    }

    std::string fname = html.substr(i, 12);
    std::string ver = normalize_klereo_version(fname.substr(4, 4));
    if (!best.found || compare_klereo_version(best.version, ver) < 0) {
      best.found = true;
      best.version = ver;
      best.filename = fname;
      best.url = std::string(KLEREO_SOFTWARE_BASE_URL) + fname;
    }
  }
}

KlereoSoftwareIndex parse_klereo_software_index(const std::string &html) {
  KlereoSoftwareIndex idx;
  scan_prefix_entries(html, "MKPC", idx.m9_mkpc);
  scan_prefix_entries(html, "MKAF", idx.display_mkaf);
  idx.ok = idx.m9_mkpc.found || idx.display_mkaf.found;
  return idx;
}

bool fetch_klereo_software_index(KlereoSoftwareIndex &out) {
#ifdef USE_ESP32
  std::string body;
  body.reserve(8192);
  static constexpr size_t MAX_HTML_BYTES = 24576;

  esp_http_client_config_t cfg = {};
  cfg.url = KLEREO_SOFTWARE_BASE_URL;
  cfg.timeout_ms = 8000;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.buffer_size = 1024;
  cfg.buffer_size_tx = 512;

  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (client == nullptr) {
    ESP_LOGW(TAG, "esp_http_client_init failed");
    return false;
  }

  esp_err_t err = esp_http_client_open(client, 0);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "HTTPS open failed (%s): %s", KLEREO_SOFTWARE_BASE_URL, esp_err_to_name(err));
    esp_http_client_cleanup(client);
    return false;
  }

  (void) esp_http_client_fetch_headers(client);
  int status = esp_http_client_get_status_code(client);
  if (status != 200) {
    ESP_LOGW(TAG, "Unexpected HTTP status %d from %s", status, KLEREO_SOFTWARE_BASE_URL);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return false;
  }

  char chunk[512];
  while (body.size() < MAX_HTML_BYTES) {
    int n = esp_http_client_read(client, chunk, sizeof(chunk));
    if (n <= 0) break;
    size_t to_append = static_cast<size_t>(n);
    if (body.size() + to_append > MAX_HTML_BYTES) {
      to_append = MAX_HTML_BYTES - body.size();
    }
    body.append(chunk, to_append);
  }

  esp_http_client_close(client);
  esp_http_client_cleanup(client);

  out = parse_klereo_software_index(body);
  if (out.ok) {
    ESP_LOGI(TAG, "Klereo software index OK: M9=%s (%s), Display=%s (%s)",
             out.m9_mkpc.found ? out.m9_mkpc.version.c_str() : "n/a",
             out.m9_mkpc.found ? out.m9_mkpc.filename.c_str() : "-",
             out.display_mkaf.found ? out.display_mkaf.version.c_str() : "n/a",
             out.display_mkaf.found ? out.display_mkaf.filename.c_str() : "-");
  } else {
    ESP_LOGW(TAG, "No MKPC/MKAF .klr entries found in Klereo software page (%zu bytes)", body.size());
  }
  return out.ok;
#else
  (void) out;
  return false;
#endif
}

}  // namespace klereo_local
}  // namespace esphome
