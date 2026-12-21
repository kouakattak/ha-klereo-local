#include "klereo_local.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#ifdef USE_NETWORK
#include "esphome/components/network/util.h"
#endif

#if defined(USE_ESP32) && defined(USE_WEBSERVER)
#include "esphome/components/web_server_base/web_server_base.h"
#endif

#ifdef USE_ESP32
#include "esphome/core/application.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#endif

namespace esphome {
namespace klereo_local {

static const char *const TAG = "klereo_local";

const char *access_level_label(AccessLevel lvl) {
  switch (lvl) {
    case AccessLevel::READONLY:  return "Readonly (0)";
    case AccessLevel::CLIENT:    return "Client (10)";
    case AccessLevel::ADVANCED:  return "Avancé (16)";
    case AccessLevel::PISCINIER: return "Piscinier (18)";
    case AccessLevel::EXPERT:    return "Expert (20)";
    case AccessLevel::SAV:       return "S.A.V. (30)";
    case AccessLevel::BE:        return "B.E. (40)";
    default:                     return "Readonly (0)";
  }
}

#ifdef USE_ESP32
static bool is_valid_access_level(uint8_t raw) {
  return raw == 0 || raw == 10 || raw == 16 || raw == 18 || raw == 20 || raw == 30 || raw == 40;
}
#endif

void KlereoLocalHub::load_runtime_config_from_nvs() {
#ifdef USE_ESP32
  nvs_handle_t h;
  if (nvs_open("klereo_cfg", NVS_READONLY, &h) != ESP_OK) return;
  uint8_t saved = 0;
  if (nvs_get_u8(h, "saved", &saved) == ESP_OK && saved == 1) {
    uint32_t v32 = 0;
    uint8_t v8 = 0;
    if (nvs_get_u32(h, "m9_addr", &v32) == ESP_OK) m9_addr_ = v32 & 0xFFFFFFu;
    if (nvs_get_u32(h, "conn_addr", &v32) == ESP_OK) connect_addr_ = v32 & 0xFFFFFFu;
    if (nvs_get_u8(h, "mode", &v8) == ESP_OK) set_mode((v8 == 1) ? BridgeMode::STANDALONE : BridgeMode::COEXISTENCE);
    if (nvs_get_u8(h, "disc", &v8) == ESP_OK) discovery_mode_ = (v8 != 0);
    if (nvs_get_u8(h, "rbac", &v8) == ESP_OK && is_valid_access_level(v8)) {
      access_level_ = static_cast<AccessLevel>(v8);
    }
    if (nvs_get_u8(h, "fw_chk", &v8) == ESP_OK) online_fw_check_ = (v8 != 0);
    if (nvs_get_u8(h, "web_srv", &v8) == ESP_OK) web_server_enabled_ = (v8 != 0);
    if (nvs_get_u8(h, "hw_filt", &v8) == ESP_OK) filter_m9_entities_ = (v8 != 0);
    if (nvs_get_u8(h, "hw_valid", &v8) == ESP_OK) hw_profile_.valid = (v8 != 0);
    if (nvs_get_u32(h, "hw_probes", &v32) == ESP_OK) hw_profile_.probes_mask = v32;
    uint16_t v16 = 0;
    if (nvs_get_u16(h, "hw_outs", &v16) == ESP_OK) hw_profile_.outs_mask = v16;
    if (nvs_get_u8(h, "hw_flags", &v8) == ESP_OK) hw_profile_.flags = v8;
    ESP_LOGI(TAG,
             "Loaded runtime config from NVS (M9=0x%06" PRIX32 ", Connect=0x%06" PRIX32
             ", mode=%s, disc=%u, rbac=%u, hw_filt=%u, hw_valid=%u)",
             m9_addr_, connect_addr_, mode_ == BridgeMode::COEXISTENCE ? "coexistence" : "standalone",
             discovery_mode_ ? 1u : 0u, static_cast<unsigned>(access_level_), filter_m9_entities_ ? 1u : 0u,
             hw_profile_.valid ? 1u : 0u);
  }
  // Alerts already notified: a reboot must not fire the Home Assistant event again
  size_t known_len = sizeof(known_alerts_);
  if (nvs_get_blob(h, "al_known", known_alerts_, &known_len) != ESP_OK || known_len != sizeof(known_alerts_) ||
      nvs_get_u16(h, "al_mask", &known_alerts_mask_) != ESP_OK) {
    known_alerts_mask_ = 0;
  }
  // Installed M9/display versions: known right after a reboot, and needed to expose their update entities
  char ver[24];
  size_t len = sizeof(ver);
  if (nvs_get_str(h, "ver_m9", ver, &len) == ESP_OK) installed_m9_ver_ = ver;
  len = sizeof(ver);
  if (nvs_get_str(h, "ver_aff", ver, &len) == ESP_OK) installed_display_ver_ = ver;
  len = sizeof(ver);
  if (nvs_get_str(h, "ver_elec", ver, &len) == ESP_OK) electrolyser_ver_ = ver;
  len = sizeof(ver);
  if (nvs_get_str(h, "ver_sens", ver, &len) == ESP_OK) sensor_board_ver_ = ver;
  uint8_t none = 0;
  if (nvs_get_u8(h, "no_sens", &none) == ESP_OK) no_sensor_board_ = none != 0;
  nvs_close(h);
#endif
}

void KlereoLocalHub::save_runtime_config_to_nvs() {
#ifdef USE_ESP32
  nvs_handle_t h;
  if (nvs_open("klereo_cfg", NVS_READWRITE, &h) != ESP_OK) return;
  nvs_set_u8(h, "saved", 1);
  nvs_set_u32(h, "m9_addr", m9_addr_);
  nvs_set_u32(h, "conn_addr", connect_addr_);
  nvs_set_u8(h, "mode", mode_ == BridgeMode::STANDALONE ? 1u : 0u);
  nvs_set_u8(h, "disc", discovery_mode_ ? 1u : 0u);
  nvs_set_u8(h, "rbac", static_cast<uint8_t>(access_level_));
  nvs_set_u8(h, "fw_chk", online_fw_check_ ? 1u : 0u);
  nvs_set_u8(h, "web_srv", web_server_enabled_ ? 1u : 0u);
  nvs_set_u8(h, "hw_filt", filter_m9_entities_ ? 1u : 0u);
  nvs_set_u8(h, "hw_valid", hw_profile_.valid ? 1u : 0u);
  nvs_set_u32(h, "hw_probes", hw_profile_.probes_mask);
  nvs_set_u16(h, "hw_outs", hw_profile_.outs_mask);
  nvs_set_u8(h, "hw_flags", hw_profile_.flags);
  nvs_commit(h);
  nvs_close(h);
#endif
}

void KlereoLocalHub::save_known_alerts_to_nvs() {
#ifdef USE_ESP32
  nvs_handle_t h;
  if (nvs_open("klereo_cfg", NVS_READWRITE, &h) != ESP_OK) return;
  nvs_set_blob(h, "al_known", known_alerts_, sizeof(known_alerts_));
  nvs_set_u16(h, "al_mask", known_alerts_mask_);
  nvs_commit(h);
  nvs_close(h);
#endif
}

void KlereoLocalHub::save_installed_versions_to_nvs() {
#ifdef USE_ESP32
  nvs_handle_t h;
  if (nvs_open("klereo_cfg", NVS_READWRITE, &h) != ESP_OK) return;
  nvs_set_str(h, "ver_m9", installed_m9_ver_.c_str());
  nvs_set_str(h, "ver_aff", installed_display_ver_.c_str());
  nvs_set_str(h, "ver_elec", electrolyser_ver_.c_str());
  nvs_set_str(h, "ver_sens", sensor_board_ver_.c_str());
  nvs_set_u8(h, "no_sens", no_sensor_board_ ? 1u : 0u);
  nvs_commit(h);
  nvs_close(h);
#endif
}

void KlereoLocalHub::publish_config_entities() {
#ifdef USE_SELECT
  if (sel_access_level_ != nullptr) sel_access_level_->publish_state(access_level_label(access_level_));
  if (sel_bridge_mode_ != nullptr) {
    sel_bridge_mode_->publish_state(mode_ == BridgeMode::STANDALONE ? "Autonome (expérimental)"
                                                                    : "Coexistence (Connect)");
  }
#endif
#ifdef USE_SWITCH
  if (sw_discovery_mode_ != nullptr) sw_discovery_mode_->publish_state(discovery_mode_);
  if (sw_online_fw_check_ != nullptr) sw_online_fw_check_->publish_state(online_fw_check_);
  if (sw_web_server_ != nullptr) sw_web_server_->publish_state(web_server_enabled_);
  if (sw_filter_m9_ != nullptr) sw_filter_m9_->publish_state(filter_m9_entities_);
#endif
#ifdef USE_TEXT_SENSOR
  if (ts_usb_status_ != nullptr) ts_usb_status_->publish_state(usb_key_.summary_string());
#endif
#ifdef USE_BINARY_SENSOR
  if (bs_usb_connected_m9_ != nullptr) bs_usb_connected_m9_->publish_state(is_usb_ready_for_m9());
#endif
  if (!discovery_mode_ && m9_addr_ == 0) {
    publish_command_status("Erreur : ID RF du M9 non configuré — activez le Mode Découverte");
    return;
  }
  publish_command_status(discovery_mode_ ? "Prêt (Mode Découverte 0 TX)"
                                         : (std::string("Prêt (") + access_level_label(access_level_) + ")"));
}

void KlereoLocalHub::publish_command_status(const std::string &msg) {
  last_cmd_status_ = msg;
  last_cmd_queued_ = false;
  last_cmd_ok_ = true;
  for (const char *prefix : {"Refusé", "Bloqué", "Échec", "Erreur"}) {
    if (msg.rfind(prefix, 0) == 0) last_cmd_ok_ = false;
  }
#ifdef USE_TEXT_SENSOR
  if (ts_last_cmd_status_ != nullptr) {
    ts_last_cmd_status_->publish_state(msg);
  }
#endif
}

void KlereoLocalHub::setup() {
  // Load any user runtime settings saved from Home Assistant (zero YAML recompile)
  load_runtime_config_from_nvs();

  // ESPHome starts its web server unconditionally: stop it on the first loop() unless it was enabled from HA
  if (!web_server_enabled_) {
    web_server_dirty_ = true;
    web_server_apply_at_ms_ = 0;
  }

  // Apply dynamic M9 hardware filtering BEFORE API/WebServer read entity internal flags
  // (safe here because KlereoLocalHub setup_priority is DATA=600 > AFTER_WIFI=250)
  apply_hardware_entity_filtering();

  // Initialize virtual USB key FIRST so NVS usb_persist_boot can remount TinyUSB MSC in <300 ms!
  if (enable_usb_key_) {
    usb_key_.begin("usb_msc");
#ifdef USE_SWITCH
    if (sw_usb_key_ != nullptr) {
      sw_usb_key_->publish_state(usb_key_.is_mounted_to_host());
    }
#endif
  }

  publish_config_entities();
  publish_module_versions();
  publish_discovery_summary(true);
#ifdef USE_BINARY_SENSOR
  if (bs_link_ok_ != nullptr) bs_link_ok_->publish_state(false);
#endif

  radio_iface_->configure(radio_cfg_);
  radio_ok_ = radio_iface_->begin();
  if (!radio_ok_) {
    ESP_LOGE(TAG, "SX1262 initialization failed! Check SPI/BUSY/DIO1/TCXO/RF_SW pins.");
    publish_command_status("Erreur : radio SX1262 non détectée (vérifiez le câblage)");
    this->mark_failed();
    return;
  }

  attach_radio_interrupt();
  // Enter continuous passive RX (240 B buffer fits even longest 0x0F=228 B or Q+R pairs)
  radio_iface_->start_rx(240, 0);
  ESP_LOGI(TAG,
           "Klereo K-Link Hub ready (mode=%s, discovery=%s, access=%s[%u], M9=0x%06" PRIX32 ", Connect=0x%06" PRIX32 ")",
           mode_ == BridgeMode::COEXISTENCE ? "coexistence" : "standalone", discovery_mode_ ? "ON (0 TX)" : "OFF",
           access_level_name(access_level_), static_cast<unsigned>(access_level_), m9_addr_,
           connect_addr_);
}

void KlereoLocalHub::dump_config() {
  ESP_LOGCONFIG(TAG, "Klereo K-Link 868 MHz Bridge:");
  ESP_LOGCONFIG(TAG, "  Mode: %s", mode_ == BridgeMode::COEXISTENCE ? "coexistence" : "standalone (experimental)");
  ESP_LOGCONFIG(TAG, "  Discovery Mode: %s", discovery_mode_ ? "YES (0 TX)" : "NO");
  ESP_LOGCONFIG(TAG, "  Access Level (RBAC): %s (%u)", access_level_name(access_level_),
                static_cast<unsigned>(access_level_));
  ESP_LOGCONFIG(TAG, "  M9 Address: 0x%06" PRIX32 " | Connect Address: 0x%06" PRIX32, m9_addr_, connect_addr_);
  ESP_LOGCONFIG(TAG, "  Virtual USB Key (TinyUSB MSC): %s",
                enable_usb_key_ ? (usb_key_.is_supported() ? "ENABLED" : "UNSUPPORTED ON THIS CHIP") : "DISABLED");
}

void KlereoLocalHub::loop() {
  poll_fw_check_result();
  poll_web_server_state();
  poll_pending_reboot();
  poll_holds(esphome::millis());  // Even without the radio: the suspension ends on time
  if (!radio_ok_) return;

  uint32_t now = esphome::millis();
  poll_radio_health(now);

  // Radio link watchdog (> 180 s without valid M9 frame)
  bool link_now = (last_m9_rx_ms_ != 0) && (now - last_m9_rx_ms_ < 180000u);
  if (link_now != link_state_) {
    link_state_ = link_now;
#ifdef USE_BINARY_SENSOR
    if (bs_link_ok_ != nullptr) {
      bs_link_ok_->publish_state(link_state_);
    }
#endif
    if (!link_state_) on_link_lost();
  }
  if (!radio_iface_->is_healthy()) return;  // After the watchdog: old measurements must not stay displayed

  // While our own TX/RX exchange is running, the radio belongs to process_tx()
  if (tx_state_ != TxState::TX_WAIT && tx_state_ != TxState::RX_WAIT) {
    process_rx();
    sample_noise_floor(now);
  }

  if (!discovery_mode_) {
    if (mode_ == BridgeMode::STANDALONE) {
      process_standalone_poll();
    }
    poll_output_recheck(now);
    process_tx();
    poll_pending_hardware_profile();
  }
  poll_usb_status(now);
  poll_module_versions(now);
  poll_m9_clock(now);
  poll_diagnostics(now);
}

// Recover from an SX1262 that stopped answering (brownout, ESD): reset it at most every 30 s.
void KlereoLocalHub::poll_radio_health(uint32_t now) {
  if (radio_iface_->is_healthy()) return;
  if (last_radio_retry_ms_ != 0 && now - last_radio_retry_ms_ < 30000u) return;
  last_radio_retry_ms_ = now;
  ESP_LOGE(TAG, "SX1262 no longer responding: resetting it");
  cancel_all_jobs("radio SX1262 réinitialisée");
  set_sync_pending(false);
  if (radio_iface_->begin()) {
    attach_radio_interrupt();
    radio_iface_->start_rx(240, 0);
    last_radio_retry_ms_ = 0;
  } else {
    publish_command_status("Erreur : radio SX1262 ne répond plus");
  }
}

// The median of spaced samples ignores K-Link frames and only follows the ambient noise.
void KlereoLocalHub::sample_noise_floor(uint32_t now) {
  if (sync_pending_ || now - last_noise_ms_ < 500u) return;
  last_noise_ms_ = now;
  noise_samples_[noise_pos_] = radio_iface_->get_rssi_inst();
  noise_pos_ = static_cast<uint8_t>((noise_pos_ + 1u) % sizeof(noise_samples_));
  if (noise_count_ < sizeof(noise_samples_)) noise_count_++;
}

float KlereoLocalHub::noise_floor_dbm() const {
  if (noise_count_ < 8) return -105.0f;
  int8_t sorted[sizeof(noise_samples_)];
  std::copy(noise_samples_, noise_samples_ + noise_count_, sorted);
  std::nth_element(sorted, sorted + noise_count_ / 2, sorted + noise_count_);
  return sorted[noise_count_ / 2];
}

void KlereoLocalHub::poll_diagnostics(uint32_t now) {
  if (now - last_diag_ms_ < 60000u) return;
  last_diag_ms_ = now;
  if (tx_state_ == TxState::IDLE && !sync_pending_) radio_iface_->check_configuration();
}

void KlereoLocalHub::process_rx() {
  uint32_t now = esphome::millis();

  if (radio_iface_->dio1_high()) {
    uint16_t irq = radio_iface_->get_irq_status();
    if (irq & Sx1262Fsk::IRQ_RX_DONE) {
      read_passive_frames();
      return;
    }
    if ((irq & Sx1262Fsk::IRQ_SYNC_WORD_VALID) && !sync_pending_) {
      set_sync_pending(true);
      sync_detected_ms_ = last_peek_ms_ = now;
      reply_rssi_ = 0;
      radio_iface_->clear_irq_status(Sx1262Fsk::IRQ_SYNC_WORD_VALID);
    }
  }

  // 240 raw bytes last 123 ms at 15625 sym/s: if RxDone has not fired after 135 ms, read what arrived and re-arm RX.
  if (sync_pending_ && (now - sync_detected_ms_ >= 135u)) read_passive_frames();
  else if (sync_pending_) peek_passive_frames(now);
}

// DIO1 wakes loop() at once: by default it runs every 16 ms, too slow to see the end of a request (18 ms).
void KlereoLocalHub::attach_radio_interrupt() {
#ifdef USE_ESP32
  esphome::setup_wake_interrupt(radio_cfg_.dio1_pin, this, esphome::gpio::INTERRUPT_RISING_EDGE);
#endif
}

void KlereoLocalHub::set_sync_pending(bool pending) {
  sync_pending_ = pending;
#ifdef USE_ESP32
  rx_high_freq_.set(pending);
#endif
}

// For each probe, the Connect asks for the configuration then the value 70 ms later: the second reply ends ~133 ms after
// the first sync word, beyond the longest window of the SX1262. So re-arm RX as soon as one reply is complete.
void KlereoLocalHub::peek_passive_frames(uint32_t now) {
  if (now - last_peek_ms_ < 4u) return;
  last_peek_ms_ = now;
  // The chip buffer still holds older frames: only look at what has been received since the sync word (1.95 B/ms)
  const uint32_t received = (now - sync_detected_ms_ - 1u) * 125u / 64u;
  if (received < 44) return;  // Shortest reply
  // The packet RSSI is the level of the Connect, whose request opened the window. A usual request ends after 18 ms.
  if (reply_rssi_ == 0 && now - sync_detected_ms_ >= 26u) reply_rssi_ = radio_iface_->get_rssi_inst();
  uint8_t raw[240] = {};
  const uint8_t len = static_cast<uint8_t>(std::min<uint32_t>(received, sizeof(raw)));
  if (!radio_iface_->read_rx_buffer(raw, len, 0)) return;  // Readable while receiving
  const auto frames = scan_raw_rx_buffer(raw, len);
  if (std::none_of(frames.begin(), frames.end(), [](const Frame &f) { return f.valid && f.is_response(); })) return;

  const int8_t rssi = radio_iface_->get_packet_rssi();
  radio_iface_->set_fs();
  radio_iface_->clear_irq_status(0xFFFF);
  set_sync_pending(false);
  radio_iface_->start_rx(240, 0);
  const bool after_request = frames.front().is_request() && reply_rssi_ != 0;
  for (const auto &f : frames) handle_decoded_frame(f, after_request && f.is_response() ? reply_rssi_ : rssi);
}

void KlereoLocalHub::read_passive_frames() {
  uint8_t raw[240] = {};
  int8_t rssi = radio_iface_->get_packet_rssi();
  radio_iface_->set_fs();
  radio_iface_->read_rx_buffer(raw, sizeof(raw), 0);
  radio_iface_->clear_irq_status(0xFFFF);
  set_sync_pending(false);
  radio_iface_->start_rx(240, 0);

  for (const auto &f : scan_raw_rx_buffer(raw, sizeof(raw))) {
    handle_decoded_frame(f, rssi);
  }
}

void KlereoLocalHub::handle_decoded_frame(const Frame &f, int8_t rssi) {
  if (!f.valid) return;

  if (discovery_mode_) {
    update_discovery_info(f, rssi);
    return;
  }
  if (m9_addr_ == 0) return;

  // Writes sent by the Connect / display: keep our cache coherent, otherwise a later Home Assistant command could be
  // skipped as "identical" or rebuilt from an outdated value.
  if (f.is_request()) {
    if (f.dst == m9_addr_ && f.body_len > 4) commit_write(f.body, f.body_len - 1u);
    return;
  }
  if (!f.is_response() || f.src != m9_addr_) return;

  const uint32_t now = esphome::millis();
  last_m9_rx_ms_ = now;
  observe_m9_hardware(f, observed_);
  ModuleVersion module;
  if (parse_module_version(f, module)) on_module_version(module);  // Our question, or the display's
#ifdef USE_SENSOR
  if (s_rssi_ != nullptr && (!s_rssi_->has_state() || now - last_rssi_publish_ms_ >= 10000u)) {
    last_rssi_publish_ms_ = now;
    s_rssi_->publish_state(rssi);
  }
#endif
  if (state_.apply_frame(f)) {
    if (f.cmd == RESP_USB_STATUS) usb_status_ms_ = now;
    if (f.cmd == RESP_SESSION) {
      set_installed_versions(KlinkState::version_from_session_id(state_.session_id1),
                             KlinkState::version_from_session_id(state_.session_id2));
    }
    if (f.cmd == RESP_CLOCK) on_m9_clock();
    publish_state_updates(f.cmd);
  }
}

uint32_t DiscoveredM9::connect_addr() const {
  if (paired_connect != 0) return paired_connect;
  uint32_t best = 0, best_frames = 0;
  for (const auto &kv : masters) {
    if (kv.first != 0 && kv.first != display_addr && kv.second > best_frames) {
      best = kv.first;
      best_frames = kv.second;
    }
  }
  return best;
}

void KlereoLocalHub::update_discovery_info(const Frame &f, int8_t rssi) {
  const uint32_t m9_addr = f.is_request() ? f.dst : f.src;
  const uint32_t peer = f.is_request() ? f.src : f.dst;
  if (m9_addr == 0 || (discovered_.count(m9_addr) == 0 && discovered_.size() >= 16)) return;
  const bool is_new = discovered_.count(m9_addr) == 0;
  auto &d = discovered_[m9_addr];

  if (f.is_response()) {
    d.replies++;
    d.avg_rssi = (d.replies == 1) ? rssi : d.avg_rssi + 0.2f * (rssi - d.avg_rssi);
    observe_m9_hardware(f, d.obs);
    if (f.cmd == RESP_BROADCAST_OUTS) {
      d.display_addr = peer;  // 0x0F is sent M9 -> Display, never to the Connect
    } else if (f.cmd == RESP_SESSION && state_.apply_frame(f) && state_.pairing[0] == m9_addr) {
      // Authoritative pairing table [M9, Display, Connect], valid for this M9 only
      d.display_addr = state_.pairing[1];
      d.paired_connect = state_.pairing[2];
    }
  }
  if (f.cmd != RESP_BROADCAST_OUTS && (d.masters.count(peer) != 0 || d.masters.size() < 4)) d.masters[peer]++;

  if (is_new || d.replies % 10 == 1) {
    ESP_LOGI(TAG, "DISCOVERY: M9=0x%06" PRIX32 " Connect=0x%06" PRIX32 " (cmd=0x%02X, %.0f dBm, frames=%" PRIu32 ")",
             m9_addr, d.connect_addr(), f.cmd, d.avg_rssi, d.replies);
  }
  publish_discovery_summary(is_new);
}

// Strongest M9 first, three at most
void KlereoLocalHub::publish_discovery_summary(bool force) {
#ifdef USE_TEXT_SENSOR
  if (ts_discovery_ == nullptr) return;
  const uint32_t now = esphome::millis();
  if (!force && now - last_discovery_publish_ms_ < 5000u) return;
  last_discovery_publish_ms_ = now;
  if (!discovery_mode_) {
    ts_discovery_->publish_state("Inactive (mode découverte désactivé)");
    return;
  }
  if (discovered_.empty()) {
    ts_discovery_->publish_state("En attente de trames K-Link…");
    return;
  }
  std::vector<std::pair<uint32_t, const DiscoveredM9 *>> list;
  for (const auto &kv : discovered_) list.emplace_back(kv.first, &kv.second);
  std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.second->avg_rssi > b.second->avg_rssi; });
  std::string text;
  for (size_t i = 0; i < list.size() && i < 3; ++i) {
    char buf[96];
    snprintf(buf, sizeof(buf), "%sM9=0x%06" PRIX32 " Connect=0x%06" PRIX32 " (%.0f dBm, %" PRIu32 " trames)",
             i > 0 ? " | " : "", list[i].first, list[i].second->connect_addr(), list[i].second->avg_rssi,
             list[i].second->replies);
    text += buf;
  }
  ts_discovery_->publish_state(text);
#else
  (void) force;
#endif
}

bool KlereoLocalHub::is_usb_ready_for_m9() const {
  return usb_key_.is_supported() && usb_key_.is_mounted_to_host() && usb_key_.is_host_enumerated() &&
         state_.usb_status_valid && state_.usb_key_present;
}

bool KlereoLocalHub::mount_usb_key(bool persist_on_reboot) {
  if (!usb_key_.is_supported()) {
    ESP_LOGW(TAG, "USB virtual key blocked: chip/build does not support ESP32-S3 TinyUSB MSC");
    publish_command_status("Refusé : stockage USB non supporté sur cet ESP (ESP32-S3 requis)");
    return false;
  }
  if (!check_access(access_level_, AccessLevel::CLIENT)) {
    publish_command_status("Refusé : exige Client (10)");
    return false;
  }
  bool ok = usb_key_.mount_to_host(persist_on_reboot);
#ifdef USE_TEXT_SENSOR
  if (ts_usb_status_ != nullptr) ts_usb_status_->publish_state(usb_key_.summary_string());
#endif
#ifdef USE_BINARY_SENSOR
  if (bs_usb_connected_m9_ != nullptr) bs_usb_connected_m9_->publish_state(is_usb_ready_for_m9());
#endif
  if (ok) publish_command_status("OK : clé USB virtuelle montée (en attente M9)");
  return ok;
}

bool KlereoLocalHub::unmount_usb_key() {
  if (!usb_key_.is_supported()) {
    publish_command_status("Refusé : stockage USB non supporté sur cet ESP (ESP32-S3 requis)");
    return false;
  }
  bool ok = usb_key_.unmount_from_host();
  state_.usb_status_valid = false;
#ifdef USE_TEXT_SENSOR
  if (ts_usb_status_ != nullptr) ts_usb_status_->publish_state(usb_key_.summary_string());
#endif
#ifdef USE_BINARY_SENSOR
  if (bs_usb_connected_m9_ != nullptr) bs_usb_connected_m9_->publish_state(false);
#endif
  if (ok) publish_command_status("OK : clé USB virtuelle éjectée");
  return ok;
}

// ============================================================================
// Native HA runtime configuration (NVS) & USB/OTA radio commands
// ============================================================================

bool KlereoLocalHub::set_runtime_access_level(AccessLevel target) {
  const bool changed = (target != access_level_);
  if (changed) cancel_all_jobs("changement de rôle");
  access_level_ = target;
  save_runtime_config_to_nvs();
  const bool high_priv = static_cast<uint8_t>(target) >= static_cast<uint8_t>(AccessLevel::PISCINIER);
  if (high_priv) {
    ESP_LOGW(TAG, "Runtime RBAC level set to %s (%u) and saved to NVS (high-privilege: chemical/VF/config unlocked)",
             access_level_name(target), static_cast<unsigned>(target));
    publish_command_status(std::string("Attention : rôle ") + access_level_label(target) +
                           (changed ? " actif — redémarrage…" : " actif (accès avancé)"));
  } else {
    ESP_LOGI(TAG, "Runtime RBAC level set to %s (%u) and saved to NVS", access_level_name(target),
             static_cast<unsigned>(target));
    publish_command_status(std::string("OK : rôle réglé sur ") + access_level_label(target) +
                           (changed ? " — redémarrage…" : ""));
  }
#ifdef USE_SELECT
  if (sel_access_level_ != nullptr) sel_access_level_->publish_state(access_level_label(access_level_));
#endif
  if (changed) {
    schedule_safe_reboot(500u);
  }
  return true;
}

bool KlereoLocalHub::set_runtime_mode(BridgeMode mode) {
  const bool refused = (mode == BridgeMode::STANDALONE && !standalone_allowed_);
  if (refused) {
    ESP_LOGW(TAG, "Standalone mode refused: locked until validated on real M9 hardware");
    publish_command_status("Refusé : mode autonome indisponible (pas encore validé sur matériel)");
  } else {
    if (mode != mode_) cancel_all_jobs("changement de mode");
    set_mode(mode);
    save_runtime_config_to_nvs();
    ESP_LOGI(TAG, "Bridge mode set to %s (saved to NVS)",
             mode_ == BridgeMode::STANDALONE ? "standalone" : "coexistence");
  }
#ifdef USE_SELECT
  if (sel_bridge_mode_ != nullptr) {
    sel_bridge_mode_->publish_state(mode_ == BridgeMode::STANDALONE ? "Autonome (expérimental)"
                                                                    : "Coexistence (Connect)");
  }
#endif
  return !refused;
}

void KlereoLocalHub::set_runtime_discovery_mode(bool enabled) {
  // Commands queued before a listen-only period must never be sent when it ends
  if (enabled != discovery_mode_) cancel_all_jobs("mode découverte");
  discovery_mode_ = enabled;
  if (enabled) discovered_.clear();
  save_runtime_config_to_nvs();
  ESP_LOGI(TAG, "Discovery mode (0 TX) set to %s (saved to NVS)", discovery_mode_ ? "ON" : "OFF");
  publish_discovery_summary(true);
#ifdef USE_SWITCH
  if (sw_discovery_mode_ != nullptr) sw_discovery_mode_->publish_state(discovery_mode_);
#endif
}

bool KlereoLocalHub::apply_discovered_rf_ids() {
  // Rank by the RSSI of the M9's own frames: a neighbour's pool may be in range, and frame counts or a single
  // pairing table say nothing about which one is ours.
  uint32_t best_addr = 0;
  const DiscoveredM9 *best = nullptr;
  const DiscoveredM9 *second = nullptr;
  for (const auto &kv : discovered_) {
    if (kv.second.replies == 0) continue;
    if (best == nullptr || kv.second.avg_rssi > best->avg_rssi) {
      second = best;
      best = &kv.second;
      best_addr = kv.first;
    } else if (second == nullptr || kv.second.avg_rssi > second->avg_rssi) {
      second = &kv.second;
    }
  }
  if (best == nullptr) {
    ESP_LOGW(TAG, "No Klereo M9 discovered yet; keep discovery_mode ON and wait ~2 minutes");
    publish_command_status("Refusé : aucun M9 détecté (attendez ~2 min près du coffret)");
    return false;
  }
  if (second != nullptr && best->avg_rssi - second->avg_rssi < 6.0f) {
    ESP_LOGW(TAG, "Two M9 with a similar signal: refusing to guess");
    publish_command_status("Refusé : plusieurs M9 au signal proche — rapprochez la passerelle de votre coffret");
    return false;
  }

  if (best_addr != m9_addr_) {  // Versions read on another M9 are meaningless here
    installed_m9_ver_.clear();
    installed_display_ver_.clear();
    electrolyser_ver_.clear();
    sensor_board_ver_.clear();
    no_sensor_board_ = false;
    save_installed_versions_to_nvs();
    known_alerts_mask_ = 0;
    save_known_alerts_to_nvs();
  }
  set_installed_versions(best->obs.m9_ver, best->obs.display_ver);
  m9_addr_ = best_addr;
  connect_addr_ = best->connect_addr();
  observed_ = best->obs;
  discovery_mode_ = false;
  discovered_.clear();
  const uint32_t remaining_s = observation_remaining_s(observed_);
  const bool save_now = observed_.hw.valid && remaining_s == 0;
  if (save_now) hw_profile_ = observed_.hw;
  hw_save_pending_ = filter_m9_entities_ && !save_now;
  save_runtime_config_to_nvs();
  ESP_LOGI(TAG, "Applied discovered RF IDs: M9=0x%06" PRIX32 ", Connect=0x%06" PRIX32 " (saved to NVS, discovery OFF)",
           m9_addr_, connect_addr_);
  publish_config_entities();
  publish_discovery_summary(true);
  if (save_now && filter_m9_entities_) {
    publish_command_status("OK : IDs RF & matériel M9 appliqués — redémarrage…");
    schedule_safe_reboot(500u);
  } else if (hw_save_pending_) {
    publish_command_status("OK : IDs RF appliqués — détection du matériel M9 (~2 min), puis redémarrage automatique");
  } else {
    publish_command_status("OK : IDs RF appliqués");
  }
  return true;
}

// A full Connect polling cycle lasts ~110 s: an earlier snapshot would hide entities that do exist.
uint32_t KlereoLocalHub::observation_remaining_s(const HwObservation &obs) {
  static constexpr uint32_t FULL_CYCLE_S = 130, GIVE_UP_S = 300;
  if (!obs.started) return FULL_CYCLE_S;
  const uint32_t elapsed_s = (esphome::millis() - obs.first_ms) / 1000u;
  if (elapsed_s < FULL_CYCLE_S) return FULL_CYCLE_S - elapsed_s;
  if (obs.seen_probe && obs.seen_out && obs.seen_extra) return 0;
  return elapsed_s < GIVE_UP_S ? GIVE_UP_S - elapsed_s : 0;
}

void KlereoLocalHub::poll_pending_hardware_profile() {
  if (!hw_save_pending_ || !observed_.hw.valid || observation_remaining_s(observed_) != 0) return;
  hw_save_pending_ = false;
  apply_detected_m9_hardware();
}

void KlereoLocalHub::schedule_safe_reboot(uint32_t delay_ms) {
  reboot_pending_ = true;
  reboot_at_ms_ = esphome::millis() + delay_ms;
}

void KlereoLocalHub::observe_m9_hardware(const Frame &f, HwObservation &obs) {
  if (!f.is_response() || f.body_len < 5) return;
  const uint8_t *b = f.body;
  const size_t n = f.body_len;
  M9HardwareProfile &hw = obs.hw;
  if (!obs.started) {
    obs.started = true;
    obs.first_ms = esphome::millis();
  }
  switch (f.cmd) {
    case RESP_PROBE_VAL: {  // 0x89: idx @4, filtered_value f32 LE @16..19
      if (n < 20) break;
      uint8_t idx = b[4];
      if (idx >= 32) break;
      uint32_t u = static_cast<uint32_t>(b[16]) | (static_cast<uint32_t>(b[17]) << 8) |
                   (static_cast<uint32_t>(b[18]) << 16) | (static_cast<uint32_t>(b[19]) << 24);
      float fval = 0.0f;
      std::memcpy(&fval, &u, sizeof(fval));
      obs.seen_probe = true;
      if (!(fval > -900.0f)) {
        if ((obs.cfg_active_probes & (1u << idx)) == 0) hw.probes_mask &= ~(1u << idx);  // Removed since
      } else {
        hw.probes_mask |= (1u << idx);
        hw.flags |= HW_FLAG_HAS_M9;
        hw.valid = true;
      }
      break;
    }
    case RESP_PROBE_CFG: {  // 0x8A: idx @4, type @20 (0xF_ = active probe)
      if (n < 21) break;
      uint8_t idx = b[4];
      if (idx >= 32) break;
      if ((b[20] & 0xF0u) != 0xF0u) {
        obs.cfg_active_probes &= ~(1u << idx);
      } else {
        obs.cfg_active_probes |= (1u << idx);
        hw.probes_mask |= (1u << idx);
        hw.flags |= HW_FLAG_HAS_M9;
        hw.valid = true;
      }
      break;
    }
    case RESP_OUT: {  // 0x96: idx @4, map @6 (31 = unmapped)
      if (n < 7) break;
      uint8_t idx = b[4];
      if (idx >= 16) break;
      obs.seen_out = true;
      if (b[6] == 31u) {
        hw.outs_mask &= static_cast<uint16_t>(~(1u << idx));
      } else {
        hw.outs_mask |= static_cast<uint16_t>(1u << idx);
        hw.flags |= HW_FLAG_HAS_M9;
        hw.valid = true;
      }
      break;
    }
    case RESP_SESSION: {  // 0xAD: M9 version @4..7, display version @8..11
      if (n < 12) break;
      auto u32 = [b](size_t i) {
        return static_cast<uint32_t>(b[i]) | (static_cast<uint32_t>(b[i + 1]) << 8) |
               (static_cast<uint32_t>(b[i + 2]) << 16) | (static_cast<uint32_t>(b[i + 3]) << 24);
      };
      obs.m9_ver = KlinkState::version_from_session_id(u32(4));
      obs.display_ver = KlinkState::version_from_session_id(u32(8));
      break;
    }
    case RESP_PARAMS: {  // 0x91: off @4, cnt @5, data @6..
      if (n < 7) break;
      uint8_t off = b[4];
      uint8_t cnt = b[5];
      if (static_cast<size_t>(7u + cnt) > n) break;
      // RegulModes u16 LE at params @130..131
      if (off <= 130 && (static_cast<uint16_t>(off) + cnt) >= 132) {
        uint16_t rm = static_cast<uint16_t>(b[6 + (130 - off)]) |
                      (static_cast<uint16_t>(b[6 + (131 - off)]) << 8);
        uint8_t trait_mode = static_cast<uint8_t>((rm >> 4) & 0x0Fu);
        if (trait_mode == 2 || trait_mode == 3 || trait_mode == 6 || trait_mode == 8) {
          hw.flags |= HW_FLAG_ELECTROLYZER;
        }
        hw.flags |= HW_FLAG_HAS_M9;
      }
      break;
    }
    case RESP_EXTRA_PARAMS: {  // 0xB0: off_lo @4, off_hi @5, cnt @6, data @7..
      if (n < 8) break;
      uint16_t off = static_cast<uint16_t>(b[4]) | (static_cast<uint16_t>(b[5]) << 8);
      uint8_t cnt = b[6];
      if (static_cast<size_t>(8u + cnt) > n) break;
      // VFOutsCount at ExtraParams @1: bits 5..3 = pump_type (1 = Bus KlereoFlô, 2 = Bus Pentair; 0 = Relay, 7 = Unmanaged)
      if (off <= 1 && (off + cnt) >= 2) {
        obs.seen_extra = true;
        uint8_t vf_raw = b[7 + (1 - off)];
        uint8_t ptype = (vf_raw >> 3) & 0x07u;
        if (ptype == 1u || ptype == 2u) {
          hw.flags |= HW_FLAG_VF_PUMP;
          if (ptype == 1u) {
            hw.flags |= HW_FLAG_KLEREOFLO;
          }
        }
        hw.flags |= HW_FLAG_HAS_M9;
      }
      // Real-time PMP telemetry block 0x0500..0x0513: watts @+4, rpm @+6
      if (off == 0x0500u && cnt >= 8) {
        uint16_t watts = static_cast<uint16_t>(b[7 + 4]) | (static_cast<uint16_t>(b[7 + 5]) << 8);
        uint16_t rpm = static_cast<uint16_t>(b[7 + 6]) | (static_cast<uint16_t>(b[7 + 7]) << 8);
        if (watts > 0 || rpm > 0) {
          hw.flags |= HW_FLAG_VF_PUMP;
          hw.flags |= HW_FLAG_HAS_M9;
        }
      }
      break;
    }
    default:
      break;
  }
}

void KlereoLocalHub::apply_hardware_entity_filtering() {
  const bool hw_filt = filter_m9_entities_;
  const bool valid = hw_profile_.valid;
  const uint32_t pm = valid ? hw_profile_.probes_mask : 0u;
  const uint16_t om = valid ? hw_profile_.outs_mask : 0u;
  const uint8_t fl = valid ? hw_profile_.flags : 0u;

  auto has_probe_any = [hw_filt, pm](uint32_t bits) { return !hw_filt || ((pm & bits) != 0u); };
  auto has_out = [hw_filt, om](uint8_t idx) { return !hw_filt || ((om & (1u << idx)) != 0u); };
  auto can = [this](AccessLevel req) { return check_access(access_level_, req); };
  auto hide_unless = [](auto *ent, bool keep) {
    if (ent != nullptr && !keep) {
      ent->set_internal(true);
    }
  };

  const bool has_m9 = !hw_filt || (valid && ((fl & HW_FLAG_HAS_M9) != 0 || pm != 0 || om != 0));
  const bool has_vf = !hw_filt || (valid && ((fl & HW_FLAG_VF_PUMP) != 0));
  const bool has_klereoflo = !hw_filt || (valid && ((fl & HW_FLAG_KLEREOFLO) != 0));
  const bool has_elec = !hw_filt || (valid && ((fl & HW_FLAG_ELECTROLYZER) != 0));
  const bool has_water = has_probe_any((1u << 16) | (1u << 2) | (1u << 12));
  const bool has_ph_probe = has_probe_any((1u << 17) | (1u << 3) | (1u << 9));
  const bool has_redox_probe = has_probe_any((1u << 18) | (1u << 4) | (1u << 10));
  const bool has_chl_probe = has_probe_any((1u << 11) | (1u << 22));
  const bool has_pressure = has_probe_any((1u << 5) | (1u << 13) | (1u << 14) | (1u << 21));
  const bool has_cover = has_probe_any(1u << 8);
  const bool has_light = has_out(0);
  const bool has_filt = has_out(1);
  const bool has_ph_out = has_out(2);
  const bool has_disinf_out = has_out(3);
  // With an electrolyser, output 3 drives it without a relay (map 31): its mode (Régulé, Traitement Choc...) still applies
  const bool has_disinf_ctrl = has_disinf_out || has_elec;
  const bool has_heat_out = has_out(4);
  const bool has_floc_out = has_out(8);
  const bool has_hyb_out = has_out(15);

#ifdef USE_SENSOR
  hide_unless(s_water_temp_, has_water);
  hide_unless(s_air_temp_, has_probe_any(1u << 1));
  hide_unless(s_air2_temp_, has_probe_any(1u << 19));
  hide_unless(s_air3_temp_, has_probe_any(1u << 20));
  hide_unless(s_box_temp_, has_probe_any(1u << 0));
  hide_unless(s_ph_, has_ph_probe);
  hide_unless(s_redox_, has_redox_probe);
  hide_unless(s_chlorine_, has_chl_probe);
  hide_unless(s_pressure_, has_pressure);
  hide_unless(s_ph_tank_, has_probe_any(1u << 6));
  hide_unless(s_chlorine_tank_, has_probe_any(1u << 7));
  hide_unless(s_floc_tank_, has_probe_any(1u << 23));
  hide_unless(s_flow1_, has_probe_any(1u << 15));
  hide_unless(s_flow2_, has_probe_any(1u << 24));
  hide_unless(s_pump_watts_, has_vf);
  hide_unless(s_pump_rpm_, has_vf);
  hide_unless(s_pump_flow_, has_vf);
  hide_unless(s_pump_speed_pct_, has_vf);
  hide_unless(s_pump_error_, has_vf);
  hide_unless(s_cell_voltage_, has_elec);
  hide_unless(s_cell_current_, has_elec);
  hide_unless(s_salt_grams_today_, has_elec);
  hide_unless(s_cell_lifetime_, has_elec);
  hide_unless(s_filtration_today_, has_filt);
  hide_unless(s_filtration_total_, has_filt);
  hide_unless(s_heating_today_, has_heat_out);
  hide_unless(s_heating_total_, has_heat_out);
  hide_unless(s_ph_today_ml_, has_ph_out);
  hide_unless(s_ph_total_l_, has_ph_out);
  hide_unless(s_trait_today_ml_, has_disinf_out);
  hide_unless(s_trait_total_l_, has_disinf_out);
  hide_unless(s_hybrid_today_ml_, has_hyb_out);
  hide_unless(s_hybrid_total_l_, has_hyb_out);
  hide_unless(s_active_alerts_, has_m9);
  hide_unless(s_clock_offset_, has_m9 && can(AccessLevel::CLIENT));  // Reading the clock requires to transmit
  for (auto *s : s_elec_temp_) hide_unless(s, has_elec);
  hide_unless(s_elec_gas_, has_elec);
  hide_unless(s_elec_lifetime_, has_elec);
  hide_unless(s_elec_min_temp_, has_elec);
  for (size_t i = 0; i < 5; ++i) {
    hide_unless(s_out_today_[i], has_out(kTimedOutIdx[i]));
    hide_unless(s_out_remaining_[i], has_out(kTimedOutIdx[i]));
  }
  hide_unless(s_regul_duration_, has_filt);
#endif
#ifdef USE_BINARY_SENSOR
  hide_unless(bs_cover_, has_cover);
  hide_unless(bs_filtration_, has_filt);
  hide_unless(bs_ph_running_, has_ph_out);
  hide_unless(bs_disinf_running_, has_disinf_out);
  hide_unless(bs_heater_running_, has_heat_out);
  hide_unless(bs_floc_running_, has_floc_out);
  hide_unless(bs_hybrid_running_, has_hyb_out);
  hide_unless(bs_shock_, has_disinf_ctrl);
  for (auto *b : bs_input_) hide_unless(b, has_m9);
#endif
#ifdef USE_SWITCH
  hide_unless(sw_lighting_, has_light && can(AccessLevel::CLIENT));
  hide_unless(sw_aux_[0], has_out(5) && can(AccessLevel::CLIENT));
  hide_unless(sw_aux_[1], has_out(6) && can(AccessLevel::CLIENT));
  hide_unless(sw_aux_[2], has_out(7) && can(AccessLevel::CLIENT));
  hide_unless(sw_aux_[3], has_out(9) && can(AccessLevel::CLIENT));
  hide_unless(sw_usb_key_, usb_key_.is_supported() && can(AccessLevel::CLIENT));
#endif
  // Schedules (read only, changed with the planning card): only those of the outputs the M9 has
#ifdef USE_TEXT_SENSOR
  for (size_t i = 0; i < kScheduleCount; ++i)
    hide_unless(ts_schedule_[i], has_out(kScheduleOutIdx[i]) && (i != kSkimmingSchedule || has_vf));  // Skimming = higher speed
#endif
#ifdef USE_SELECT
  hide_unless(sel_pool_mode_, has_m9 && can(AccessLevel::CLIENT));
  hide_unless(sel_filtration_mode_, has_filt && can(AccessLevel::CLIENT));
  hide_unless(sel_lighting_mode_, has_light && can(AccessLevel::CLIENT));
  hide_unless(sel_heater_mode_, has_heat_out && can(AccessLevel::CLIENT));
  hide_unless(sel_heater_type_, has_heat_out && can(AccessLevel::PISCINIER));
  hide_unless(sel_ph_mode_, has_ph_out && can(AccessLevel::PISCINIER));
  hide_unless(sel_ph_type_, has_ph_out && can(AccessLevel::EXPERT));
  hide_unless(sel_disinf_mode_, has_disinf_ctrl && can(AccessLevel::PISCINIER));
  hide_unless(sel_trait_type_, has_disinf_ctrl && can(AccessLevel::EXPERT));
  hide_unless(sel_floc_mode_, has_floc_out && can(AccessLevel::PISCINIER));

  hide_unless(sel_aux_mode_[0], has_out(5) && can(AccessLevel::CLIENT));
  hide_unless(sel_aux_mode_[1], has_out(6) && can(AccessLevel::CLIENT));
  hide_unless(sel_aux_mode_[2], has_out(7) && can(AccessLevel::CLIENT));
  hide_unless(sel_aux_mode_[3], has_out(9) && can(AccessLevel::CLIENT));
#endif
#ifdef USE_NUMBER
  hide_unless(num_water_setpoint_, has_heat_out && can(AccessLevel::CLIENT));
  hide_unless(num_heat_control_time_, has_heat_out && can(AccessLevel::ADVANCED));
  hide_unless(num_ph_setpoint_, (has_ph_out || has_ph_probe) && can(AccessLevel::ADVANCED));
  hide_unless(num_ph_max_day_, has_ph_out && can(AccessLevel::PISCINIER));
  hide_unless(num_redox_setpoint_, (has_disinf_ctrl || has_redox_probe) && can(AccessLevel::ADVANCED));
  hide_unless(num_chlorine_setpoint_, has_chl_probe && can(AccessLevel::ADVANCED));
  hide_unless(num_trait_max_day_, has_disinf_out && can(AccessLevel::PISCINIER));
  hide_unless(num_shock_offset_, has_disinf_ctrl && can(AccessLevel::EXPERT));
  hide_unless(num_trait_hold_, (has_ph_out || has_disinf_ctrl) && can(AccessLevel::CLIENT));
  hide_unless(num_ph_hold_, has_ph_out && can(AccessLevel::CLIENT));
  hide_unless(num_clean_filter_, has_pressure && can(AccessLevel::ADVANCED));
  hide_unless(num_frost_threshold_, has_filt && can(AccessLevel::CLIENT));
  hide_unless(num_max_filter_time_, has_filt && can(AccessLevel::CLIENT));
  for (int i = 0; i < 4; ++i) hide_unless(num_vf_pct_[i], has_klereoflo && can(AccessLevel::EXPERT));
  hide_unless(num_light_auto_off_, has_light && can(AccessLevel::CLIENT));
  hide_unless(num_aux_auto_off_[0], has_out(5) && can(AccessLevel::CLIENT));
  hide_unless(num_aux_auto_off_[1], has_out(6) && can(AccessLevel::CLIENT));
  hide_unless(num_aux_auto_off_[2], has_out(7) && can(AccessLevel::CLIENT));
  hide_unless(num_aux_auto_off_[3], has_out(9) && can(AccessLevel::CLIENT));
  hide_unless(num_pool_volume_, has_m9 && can(AccessLevel::PISCINIER));
  hide_unless(num_pump_flow_cfg_, has_m9 && can(AccessLevel::PISCINIER));
  hide_unless(num_display_brightness_, has_m9 && can(AccessLevel::CLIENT));
  hide_unless(num_display_contrast_, has_m9 && can(AccessLevel::CLIENT));
#endif
#ifdef USE_BUTTON
  hide_unless(btn_sync_clock_, has_m9 && can(AccessLevel::CLIENT));
  hide_unless(btn_usb_backup_, usb_key_.is_supported() && can(AccessLevel::ADVANCED));
#endif
#ifdef USE_TEXT_SENSOR
  hide_unless(ts_last_alert_, has_m9);
  hide_unless(ts_alert_list_, has_m9);
  hide_unless(ts_regul_schedule_, has_filt);
  hide_unless(ts_hybrid_mode_, has_hyb_out);
  hide_unless(ts_filt_speed_, has_filt && has_vf);
  for (auto *t : ts_input_role_) hide_unless(t, has_m9);
  // Reading them takes a few transmissions: without the right to transmit, only show what is already known
  hide_unless(ts_electrolyser_ver_, !electrolyser_ver_.empty() || (has_elec && can(AccessLevel::CLIENT)));
  hide_unless(ts_sensor_board_ver_,
              !sensor_board_ver_.empty() || (has_m9 && !no_sensor_board_ && can(AccessLevel::CLIENT)));
#endif
#ifdef USE_EVENT
  hide_unless(ev_alert_, has_m9);
#endif
#ifdef USE_UPDATE
  // Home Assistant shows an update entity without versions as "up to date": hide it until the version has been read
  hide_unless(upd_m9_fw_, !installed_m9_ver_.empty());
  hide_unless(upd_display_fw_, !installed_display_ver_.empty());
#endif

  ESP_LOGI(TAG, "Entity filter applied (hw_filt=%u, valid=%u, rbac=%u, probes=0x%08" PRIX32 ", outs=0x%04X, flags=0x%02X)",
           hw_filt ? 1u : 0u, valid ? 1u : 0u, static_cast<unsigned>(access_level_), pm,
           static_cast<unsigned>(om), static_cast<unsigned>(fl));
}

void KlereoLocalHub::set_filter_m9_entities(bool enabled) {
  filter_m9_entities_ = enabled;
  save_runtime_config_to_nvs();
#ifdef USE_SWITCH
  if (sw_filter_m9_ != nullptr) sw_filter_m9_->publish_state(filter_m9_entities_);
#endif
  ESP_LOGI(TAG, "M9 hardware entity filter set to %s (saved to NVS, rebooting to apply)",
           filter_m9_entities_ ? "ON" : "OFF");
  publish_command_status(filter_m9_entities_ ? "OK : filtre matériel M9 activé — redémarrage…"
                                             : "OK : toutes les entités M9 exposées — redémarrage…");
  schedule_safe_reboot(500u);
}

bool KlereoLocalHub::apply_detected_m9_hardware() {
  // During discovery, use what was heard from the configured M9, or from the strongest one
  const HwObservation *obs = &observed_;
  if (discovery_mode_) {
    const DiscoveredM9 *best = nullptr;
    for (const auto &kv : discovered_) {
      if (kv.second.replies == 0 || (m9_addr_ != 0 && kv.first != m9_addr_)) continue;
      if (best == nullptr || kv.second.avg_rssi > best->avg_rssi) best = &kv.second;
    }
    if (best != nullptr) obs = &best->obs;
  }
  if (!obs->hw.valid) {
    ESP_LOGW(TAG, "No M9 hardware frames observed yet; wait ~2 min near M9 before refreshing hardware profile");
    publish_command_status("Refusé : aucune trame M9 reçue pour détecter le matériel");
    return false;
  }
  const uint32_t remaining_s = observation_remaining_s(*obs);
  if (remaining_s != 0) {
    publish_command_status("Refusé : observation du M9 en cours (encore ~" + std::to_string(remaining_s) + " s)");
    return false;
  }
  hw_profile_ = obs->hw;
  set_installed_versions(obs->m9_ver, obs->display_ver);
  save_runtime_config_to_nvs();
  ESP_LOGI(TAG, "Saved detected M9 hardware profile (probes=0x%08" PRIX32 ", outs=0x%04X, flags=0x%02X) — rebooting",
           hw_profile_.probes_mask, static_cast<unsigned>(hw_profile_.outs_mask),
           static_cast<unsigned>(hw_profile_.flags));
  publish_command_status("OK : matériel M9 détecté enregistré — redémarrage…");
  schedule_safe_reboot(500u);
  return true;
}

void KlereoLocalHub::set_online_fw_check(bool enabled) {
  online_fw_check_ = enabled;
  save_runtime_config_to_nvs();
  ESP_LOGI(TAG, "Klereo online firmware check: %s", online_fw_check_ ? "ENABLED" : "DISABLED (100% offline)");
#ifdef USE_SWITCH
  if (sw_online_fw_check_ != nullptr) sw_online_fw_check_->publish_state(online_fw_check_);
#endif
}

void KlereoLocalHub::set_web_server_enabled(bool enabled) {
#if defined(USE_ESP32) && !defined(USE_WEBSERVER)
  if (enabled) {
    ESP_LOGW(TAG, "Cannot enable local web server: web_server component not compiled into this firmware");
    publish_command_status("Refusé : interface web non incluse dans ce firmware");
  }
  web_server_enabled_ = false;
#ifdef USE_SWITCH
  if (sw_web_server_ != nullptr) sw_web_server_->publish_state(false);
#endif
  return;
#else
  web_server_enabled_ = enabled;
  save_runtime_config_to_nvs();
  ESP_LOGI(TAG, "Local web server: %s (saved to NVS)", web_server_enabled_ ? "ENABLED (port 80)" : "DISABLED");
#ifdef USE_SWITCH
  if (sw_web_server_ != nullptr) sw_web_server_->publish_state(web_server_enabled_);
#endif
  publish_command_status(web_server_enabled_ ? "OK : interface web locale activée (port 80)"
                                             : "OK : interface web locale désactivée");
  web_server_dirty_ = true;
  // Delay stop briefly (250 ms) so an HTTP response finishes flushing if toggled from the web UI itself.
  web_server_apply_at_ms_ = web_server_enabled_ ? 0u : (esphome::millis() + 250u);
#endif
}

void KlereoLocalHub::poll_pending_reboot() {
  uint32_t now = esphome::millis();
  if (reboot_pending_ && static_cast<int32_t>(now - reboot_at_ms_) >= 0) {
    reboot_pending_ = false;
#ifdef USE_ESP32
    ESP_LOGI(TAG, "Executing scheduled safe reboot to apply hardware entity filter");
    esphome::App.safe_reboot();
#endif
  }
}

void KlereoLocalHub::poll_web_server_state() {
  // Also called by KlereoWebServerSwitch, which keeps running when the hub failed (no radio): reboots must still work
  poll_pending_reboot();
  uint32_t now = esphome::millis();
  if (!web_server_dirty_) return;
  if (web_server_apply_at_ms_ != 0 && static_cast<int32_t>(now - web_server_apply_at_ms_) < 0) {
    return;
  }
#if defined(USE_ESP32) && defined(USE_WEBSERVER)
  auto *base = esphome::web_server_base::global_web_server_base;
  if (base == nullptr) return;
  if (!web_server_enabled_ && web_server_applied_) {
    base->deinit();
    web_server_applied_ = false;
    ESP_LOGI(TAG, "Local web server listener stopped");
  } else if (web_server_enabled_ && !web_server_applied_) {
    base->init();
    web_server_applied_ = true;
    ESP_LOGI(TAG, "Local web server listener started (port %u)", static_cast<unsigned>(base->get_port()));
  }
#elif !defined(USE_ESP32)
  web_server_applied_ = web_server_enabled_;
#endif
  web_server_dirty_ = false;
  web_server_apply_at_ms_ = 0;
}

void KlereoLocalHub::set_installed_versions(const std::string &m9_ver, const std::string &display_ver) {
  // An unreadable version never erases a known one
  const std::string m9 = m9_ver.empty() ? installed_m9_ver_ : normalize_klereo_version(m9_ver);
  const std::string display = display_ver.empty() ? installed_display_ver_ : normalize_klereo_version(display_ver);
  if (m9 == installed_m9_ver_ && display == installed_display_ver_) return;
  installed_m9_ver_ = m9;
  installed_display_ver_ = display;
  save_installed_versions_to_nvs();
  ESP_LOGI(TAG, "Installed Klereo firmware: M9=%s Display=%s", m9.c_str(), display.c_str());
#ifdef USE_UPDATE
  if (upd_m9_fw_ != nullptr) upd_m9_fw_->refresh_from_hub();
  if (upd_display_fw_ != nullptr) upd_display_fw_->refresh_from_hub();
#endif
}

void KlereoLocalHub::fw_check_task_entry(void *param) {
#ifdef USE_ESP32
  auto *hub = static_cast<KlereoLocalHub *>(param);
  KlereoSoftwareIndex res;
  if (fetch_klereo_software_index(res)) {
    hub->fw_pending_result_ = res;
    hub->fw_result_ready_.store(true, std::memory_order_release);
  }
  hub->fw_task_running_.store(false, std::memory_order_release);
  vTaskDelete(nullptr);
#else
  (void) param;
#endif
}

void KlereoLocalHub::trigger_klereo_fw_check(bool force) {
  if (!online_fw_check_ && !force) {
    ESP_LOGD(TAG, "Skipping Klereo online firmware check (disabled)");
    return;
  }
  uint32_t now = esphome::millis();
  if (!force && last_fw_check_ms_ != 0 && (now - last_fw_check_ms_) < 15000u) {
    return;
  }
#ifdef USE_ESP32
#ifdef USE_NETWORK
  if (!esphome::network::is_connected()) {
    ESP_LOGD(TAG, "Network not connected yet; deferring Klereo firmware check");
    return;
  }
#endif
  bool expected = false;
  if (fw_result_ready_.load(std::memory_order_acquire)) {
    return;
  }
  if (!fw_task_running_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
    ESP_LOGD(TAG, "Klereo firmware check already running");
    return;
  }
  last_fw_check_ms_ = now;
  if (xTaskCreate(&KlereoLocalHub::fw_check_task_entry, "klereo_fw_chk", 8192, this, 1, nullptr) != pdPASS) {
    fw_task_running_.store(false, std::memory_order_release);
    ESP_LOGW(TAG, "Failed to start Klereo firmware check task");
  }
#else
  last_fw_check_ms_ = now;
#endif
}

void KlereoLocalHub::poll_fw_check_result() {
  if (fw_result_ready_.exchange(false, std::memory_order_acquire)) {
    apply_software_index(fw_pending_result_);
  }
}

void KlereoLocalHub::apply_software_index(const KlereoSoftwareIndex &idx) {
  if (!idx.ok) return;
  latest_sw_ = idx;
#ifdef USE_TEXT_SENSOR
  if (ts_klereo_latest_fw_ != nullptr) {
    std::string summary;
    if (latest_sw_.m9_mkpc.found) summary += "M9: " + latest_sw_.m9_mkpc.version;
    if (latest_sw_.display_mkaf.found) {
      if (!summary.empty()) summary += " · ";
      summary += "Aff: " + latest_sw_.display_mkaf.version;
    }
    if (!summary.empty()) ts_klereo_latest_fw_->publish_state(summary);
  }
#endif
#ifdef USE_UPDATE
  if (upd_m9_fw_ != nullptr) upd_m9_fw_->refresh_from_hub();
  if (upd_display_fw_ != nullptr) upd_display_fw_->refresh_from_hub();
#endif
}

}  // namespace klereo_local
}  // namespace esphome
