// K-Link transmitter (queue, CCA, duty cycle, ACK matching) and high-level command API of KlereoLocalHub.
#include "klereo_local.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace klereo_local {

static const char *const TAG = "klereo_local.tx";

static constexpr size_t MAX_USER_JOBS = 16;
static constexpr uint32_t USER_JOB_TTL_MS = 15000;       // Never execute a command the user gave up on long ago
static constexpr uint32_t BACKGROUND_JOB_TTL_MS = 2000;
static constexpr uint32_t TX_GAP_MS = 300;
static constexpr uint32_t CCA_QUIET_MS = 50;
static constexpr uint32_t CCA_MAX_SAMPLE_GAP_MS = 25;    // Shorter than any K-Link frame: none can be missed
static constexpr uint32_t TURNAROUND_WAIT_MS = 20;       // Busy-wait only for the end of TX: the M9 replies in ~2.5 ms

// Raw length after the sync word: (11 B header + body + ck + 0x01) x 2 (Manchester) + end-of-packet byte
static uint32_t raw_len_for_body(size_t body_no_ck_len) { return static_cast<uint32_t>((body_no_ck_len + 13u) * 2u + 1u); }

struct WriteView {
  uint8_t cmd = 0;
  uint16_t off = 0;
  size_t len = 0;
  size_t data_pos = 0;
};

static bool parse_write(const uint8_t *body, size_t body_len, WriteView &out) {
  if (body_len < 4) return false;
  out.cmd = body[3];
  if (out.cmd == CMD_WRITE_PARAMS && body_len >= 6) {
    out.off = body[4];
    out.len = body[5];
    out.data_pos = 6;
  } else if (out.cmd == CMD_WRITE_EXTRA_PARAMS && body_len >= 7) {
    out.off = static_cast<uint16_t>(body[4] | (body[5] << 8));
    out.len = body[6];
    out.data_pos = 7;
  } else {
    return false;
  }
  return out.data_pos + out.len <= body_len;
}

// ============================================================================
// Transmitter
// ============================================================================

void KlereoLocalHub::set_tx_state(TxState st) {
  tx_state_ = st;
  step_started_ms_ = esphome::millis();
#ifdef USE_ESP32
  high_freq_.set(st != TxState::IDLE);
#endif
}

void KlereoLocalHub::process_tx() {
  const uint32_t now = esphome::millis();
  switch (tx_state_) {
    case TxState::IDLE:
      if (now - last_tx_end_ms_ < TX_GAP_MS || !activate_next_job()) return;
      set_tx_state(TxState::CCA);
      quiet_since_ms_ = now;
      last_cca_sample_ms_ = now;
      break;
    case TxState::CCA:
      step_cca(now);
      break;
    case TxState::TX_WAIT:
      step_tx_wait();
      break;
    case TxState::RX_WAIT:
      step_rx_wait();
      break;
  }
}

bool KlereoLocalHub::activate_next_job() {
  if (job_active_) return true;  // Retry of the current job
  auto &queue = user_queue_.empty() ? background_queue_ : user_queue_;
  if (queue.empty()) return false;
  active_job_ = std::move(queue.front());
  queue.pop_front();
  job_active_ = true;
  if (!materialize_rmw(active_job_, state_)) {
    fail_job("registre M9 à relire (attendez ~2 min)");
    return false;
  }
  return true;
}

// A broadcast of the M9 that crossed our command may have put the previous state back: read the output again.
void KlereoLocalHub::poll_output_recheck(uint32_t now) {
  if (recheck_out_ms_ == 0 || static_cast<int32_t>(now - recheck_out_ms_) < 0 || !is_tx_idle()) return;
  recheck_out_ms_ = 0;
  TxJob job;
  job.background = true;
  job.body_no_ck = build_read_out(next_cnt(), recheck_out_);
  job.expected_reply_cmd = RESP_OUT;
  job.expected_rx_raw_len = 80;
  job.created_ms = now;
  background_queue_.push_back(std::move(job));
}

void KlereoLocalHub::step_cca(uint32_t now) {
  const uint32_t ttl = active_job_.background ? BACKGROUND_JOB_TTL_MS : USER_JOB_TTL_MS;
  if (now - active_job_.created_ms > ttl) {
    fail_job("canal radio occupé");
    return;
  }
  // A frame being received must be read first (TX and RX share the same buffer)
  const float threshold = std::min(-60.0f, std::max(-95.0f, noise_floor_dbm() + 10.0f));
  const bool loud = radio_iface_->get_rssi_inst() >= threshold;
  // Noise peaks are isolated, a frame lasts 20 ms or more: the channel is busy after 3 loud samples in a row
  if (!loud) loud_samples_ = 0;
  else if (loud_samples_ < 3 && now != last_cca_sample_ms_) loud_samples_++;
  const bool busy = sync_pending_ || loud_samples_ >= 3;
  if (busy || now - last_cca_sample_ms_ > CCA_MAX_SAMPLE_GAP_MS) quiet_since_ms_ = now;
  last_cca_sample_ms_ = now;
  if (!busy && !loud && now - quiet_since_ms_ >= CCA_QUIET_MS) begin_transmission(now);
}

void KlereoLocalHub::begin_transmission(uint32_t now) {
  auto raw = encode_tx_after_sync(connect_addr_, m9_addr_, active_job_.body_no_ck.data(), active_job_.body_no_ck.size(),
                                  0x0043);
  if (raw.empty() || raw.size() > 250) {
    ESP_LOGE(TAG, "Invalid TX frame length (%u B)", static_cast<unsigned>(raw.size()));
    fail_job("trame invalide");
    return;
  }
  tx_airtime_ms_ = klink_airtime_ms(raw.size());
  if (!duty_.allows(now, tx_airtime_ms_, active_job_.background)) {
    ESP_LOGW(TAG, "1%% duty cycle budget exhausted (%" PRIu32 " ms in the last hour)", duty_.used_ms(now));
    if (active_job_.background) next_poll_ms_ = now + 60000u;
    fail_job("limite d'émission radio atteinte (1 % par heure)");
    return;
  }
  // Scale the RX window with the expected reply airtime (0.512 ms per raw byte; 168 B 0xAE = ~89 ms)
  rx_timeout_ms_ = std::max<uint32_t>(90u, 35u + (static_cast<uint32_t>(active_job_.expected_rx_raw_len) * 60u) / 100u);
  set_sync_pending(false);
  if (!radio_iface_->start_tx(raw.data(), static_cast<uint8_t>(raw.size()))) {
    finish_attempt(AttemptResult::NO_REPLY);
    return;
  }
  duty_.add(now, tx_airtime_ms_);
  set_tx_state(TxState::TX_WAIT);
}

void KlereoLocalHub::step_tx_wait() {
  if (esphome::millis() - step_started_ms_ + TURNAROUND_WAIT_MS < tx_airtime_ms_) return;
  // The reply starts ~250 us after the end of our frame: switch to RX without waiting for the next loop()
  for (int i = 0; i < 500; ++i) {
    const uint32_t elapsed = esphome::millis() - step_started_ms_;
    if (radio_iface_->dio1_high() || elapsed >= tx_airtime_ms_) {
      const uint16_t irq = radio_iface_->get_irq_status();
      if (irq & Sx1262Fsk::IRQ_TX_DONE) {
        radio_iface_->start_rx(active_job_.expected_rx_raw_len, rx_timeout_ms_);
        rx_saw_sync_ = false;
        set_tx_state(TxState::RX_WAIT);
        return;
      }
      if ((irq & Sx1262Fsk::IRQ_TIMEOUT) || elapsed > tx_airtime_ms_ + 15u) break;
    }
    esphome::delayMicroseconds(100);
  }
  ESP_LOGW(TAG, "SX1262 TX timeout");
  finish_attempt(AttemptResult::NO_REPLY);
}

void KlereoLocalHub::step_rx_wait() {
  bool finished = esphome::millis() - step_started_ms_ >= rx_timeout_ms_ + 30u;
  if (radio_iface_->dio1_high()) {
    const uint16_t irq = radio_iface_->get_irq_status();
    if (irq & Sx1262Fsk::IRQ_SYNC_WORD_VALID) {
      rx_saw_sync_ = true;
      if (!(irq & (Sx1262Fsk::IRQ_RX_DONE | Sx1262Fsk::IRQ_TIMEOUT))) {
        radio_iface_->clear_irq_status(Sx1262Fsk::IRQ_SYNC_WORD_VALID);
      }
    }
    if (irq & Sx1262Fsk::IRQ_RX_DONE) rx_saw_sync_ = true;
    if (irq & (Sx1262Fsk::IRQ_RX_DONE | Sx1262Fsk::IRQ_TIMEOUT)) finished = true;
  }
  if (!finished) return;

  AttemptResult result = AttemptResult::NO_REPLY;
  // A reply shorter than expected (e.g. ACK/NACK instead of 0xAE) never raises RxDone: decode what was received
  if (rx_saw_sync_) {
    uint8_t raw[240] = {};
    const uint8_t len = std::min<uint8_t>(active_job_.expected_rx_raw_len, sizeof(raw));
    const int8_t rssi = radio_iface_->get_packet_rssi();
    radio_iface_->set_fs();
    radio_iface_->read_rx_buffer(raw, len, 0);
    radio_iface_->clear_irq_status(0xFFFF);
    for (const auto &f : scan_raw_rx_buffer(raw, len)) {
      handle_decoded_frame(f, rssi);
      // The M9 echoes our counter: a reply meant for the Connect must not validate our command
      if (!f.is_response() || f.src != m9_addr_ || f.dst != connect_addr_ || f.cnt != active_job_.body_no_ck[1]) continue;
      if (f.cmd == RESP_ACK_ERR) result = AttemptResult::NACK;
      else if (f.cmd == active_job_.expected_reply_cmd || f.cmd == RESP_ACK_OK) result = AttemptResult::ACK;
    }
  }
  finish_attempt(result);
}

void KlereoLocalHub::finish_attempt(AttemptResult result) {
  last_tx_end_ms_ = esphome::millis();
  set_sync_pending(false);
  radio_iface_->start_rx(240, 0);  // Resume passive reception immediately

  const uint8_t cmd = active_job_.body_no_ck[3];
  if (result == AttemptResult::ACK) {
    ESP_LOGD(TAG, "TX cmd=0x%02X ACK received", cmd);
    if (!active_job_.background) {
      const std::vector<uint8_t> body = active_job_.body_no_ck;
      finish_job();
      commit_write(body.data(), body.size());
#ifdef USE_NUMBER
#endif
      if (cmd == CMD_TRAIT_HOLD) {  // body[5] = 2 for pH only, 3 for the disinfectant only
        const uint8_t target = body[2] >= 2 ? body[5] : 0;
        if (target == 0) start_hold(0, body[4], last_tx_end_ms_);
        if (target != 3) start_hold(1, body[4], last_tx_end_ms_);
      }
      if (cmd == CMD_SET_CLOCK) next_clock_poll_ms_ = last_tx_end_ms_ + 2000u;  // Show the corrected offset
      if (is_tx_idle()) publish_command_status("OK : confirmé par le M9");
      if (cmd == CMD_SET_OUT) {
        recheck_out_ = body[4];
        recheck_out_ms_ = last_tx_end_ms_ + 3000u;
      }
      if (cmd == CMD_SET_PLAGES) {  // Read it back: the M9 has the last word
        const bool vf = body[4] == 0xFE;
        TxJob job;
        job.background = true;
        job.body_no_ck = build_read_plan(next_cnt(), vf ? 1 : body[4]);
        job.expected_reply_cmd = RESP_PLAN;
        job.expected_rx_raw_len = vf ? 114 : 66;
        job.created_ms = esphome::millis();
        background_queue_.push_back(std::move(job));
      }
      return;
    }
    finish_job();
  } else if (result == AttemptResult::NACK) {
    ESP_LOGW(TAG, "TX cmd=0x%02X rejected by M9 (NACK 0x85)", cmd);
    const bool background = active_job_.background;
    finish_job();
    if (!background) publish_command_status("Refusé par le coffret M9 (NACK 0x85)");
  } else if (active_job_.retries_left > 1) {
    active_job_.retries_left--;
    ESP_LOGW(TAG, "TX cmd=0x%02X no ACK, retrying (%u left)", cmd, active_job_.retries_left);
    set_tx_state(TxState::IDLE);  // job_active_ stays true: retried after TX_GAP_MS
  } else {
    fail_job("pas de réponse du M9");
  }
}

void KlereoLocalHub::finish_job() {
  job_active_ = false;
  active_job_ = TxJob();
  set_tx_state(TxState::IDLE);
}

void KlereoLocalHub::fail_job(const std::string &reason) {
  const bool background = active_job_.background;
  const std::vector<uint8_t> body = active_job_.body_no_ck;
  finish_job();
  if (background) return;
  ESP_LOGE(TAG, "TX cmd=0x%02X failed: %s", body[3], reason.c_str());
  // The write may have been applied with a lost ACK: do not deduplicate against the old value any more
  forget_write(body.data(), body.size());
  publish_command_status("Échec : " + reason);
}

void KlereoLocalHub::cancel_all_jobs(const char *reason) {
  const bool had_user_job = !user_queue_.empty() || (job_active_ && !active_job_.background);
  if (job_active_) forget_write(active_job_.body_no_ck.data(), active_job_.body_no_ck.size());
  const bool on_air = tx_state_ == TxState::TX_WAIT || tx_state_ == TxState::RX_WAIT;
  user_queue_.clear();
  background_queue_.clear();
  finish_job();
  if (on_air) {
    last_tx_end_ms_ = esphome::millis();
    radio_iface_->set_fs();
    radio_iface_->start_rx(240, 0);
  }
  if (had_user_job) publish_command_status(std::string("Échec : commande annulée (") + reason + ")");
}

// ============================================================================
// Cache coherency: pending writes, read-modify-write, ACK commit
// ============================================================================

bool KlereoLocalHub::effective_bytes(uint8_t write_cmd, uint16_t off, size_t len, uint8_t *out) const {
  const bool is_param = write_cmd == CMD_WRITE_PARAMS;
  const uint8_t *cache = is_param ? state_.params : state_.extra;
  if (off + len > 256u || len > 32u) return false;
  bool known[32];
  for (size_t i = 0; i < len; ++i) {
    const uint8_t pos = static_cast<uint8_t>(off + i);
    known[i] = is_param ? state_.has_param_range(pos, 1) : state_.has_extra_range(pos, 1);
    out[i] = cache[pos];
  }
  auto overlay = [&](const TxJob &job) {
    WriteView w;
    if (!parse_write(job.body_no_ck.data(), job.body_no_ck.size(), w) || w.cmd != write_cmd) return;
    for (size_t i = 0; i < w.len; ++i) {
      const size_t pos = w.off + i;
      if (pos < off || pos >= off + len) continue;
      uint8_t &dst = out[pos - off];
      if (job.rmw_mask != 0) {
        const uint8_t m = static_cast<uint8_t>(job.rmw_mask >> (8u * i));
        dst = static_cast<uint8_t>((dst & ~m) | (static_cast<uint8_t>(job.rmw_bits >> (8u * i)) & m));
      } else {
        dst = job.body_no_ck[w.data_pos + i];
        known[pos - off] = true;
      }
    }
  };
  if (job_active_) overlay(active_job_);
  for (const auto &job : user_queue_) overlay(job);
  return std::all_of(known, known + len, [](bool k) { return k; });
}

bool KlereoLocalHub::materialize_rmw(TxJob &job, const KlinkState &st) {
  if (job.rmw_mask == 0) return true;
  WriteView w;
  if (!parse_write(job.body_no_ck.data(), job.body_no_ck.size(), w)) return false;
  const uint8_t off = static_cast<uint8_t>(w.off);
  const uint8_t len = static_cast<uint8_t>(w.len);
  const bool is_param = w.cmd == CMD_WRITE_PARAMS;
  if (!(is_param ? st.has_param_range(off, len) : st.has_extra_range(off, len))) return false;
  const uint8_t *cache = is_param ? st.params : st.extra;
  for (size_t i = 0; i < w.len; ++i) {
    const uint8_t m = static_cast<uint8_t>(job.rmw_mask >> (8u * i));
    job.body_no_ck[w.data_pos + i] =
        static_cast<uint8_t>((cache[off + i] & ~m) | (static_cast<uint8_t>(job.rmw_bits >> (8u * i)) & m));
  }
  job.rmw_mask = 0;
  return true;
}

// Called for our acknowledged writes and for the writes of the Connect / display overheard on the air.
void KlereoLocalHub::commit_write(const uint8_t *body, size_t len) {
  WriteView w;
  if (parse_write(body, len, w)) {
    if (w.cmd == CMD_WRITE_PARAMS) {
      state_.store_params(static_cast<uint8_t>(w.off), body + w.data_pos, w.len);
      publish_state_updates(RESP_PARAMS);
    } else {
      state_.store_extra(w.off, body + w.data_pos, w.len);
      publish_state_updates(RESP_EXTRA_PARAMS);
    }
  } else if (len >= 7 && body[3] == CMD_SET_AUTO_OFF && body[4] < 16) {
    auto &o = state_.outs[body[4]];
    o.off_delay = static_cast<uint16_t>(body[5] | (body[6] << 8));
    o.off_delay_valid = true;
    publish_state_updates(RESP_OUT);
  } else if (len >= 17 && body[3] == CMD_SET_PLAGES && state_.store_plan(body[4], body + 5, len - 5)) {
    publish_state_updates(RESP_PLAN);
  }
}

void KlereoLocalHub::forget_write(const uint8_t *body, size_t len) {
  WriteView w;
  if (parse_write(body, len, w)) {
    if (w.cmd == CMD_WRITE_PARAMS) state_.forget_params(static_cast<uint8_t>(w.off), w.len);
    else state_.forget_extra(w.off, w.len);
  } else if (len >= 5 && body[3] == CMD_SET_AUTO_OFF && body[4] < 16) {
    state_.outs[body[4]].off_delay_valid = false;
  }
}

// ============================================================================
// Queueing
// ============================================================================

bool KlereoLocalHub::refuse(const std::string &reason) {
  ESP_LOGW(TAG, "Command refused: %s", reason.c_str());
  publish_command_status("Refusé : " + reason);
  return false;
}

bool KlereoLocalHub::require_level(AccessLevel req) {
  if (check_access(access_level_, req)) return true;
  return refuse(std::string("exige ") + access_level_label(req));
}

bool KlereoLocalHub::enqueue_tx(TxJob job) {
  if (!radio_ok_) return refuse("radio SX1262 absente");
  if (discovery_mode_) return refuse("Mode Découverte actif (0 TX)");
  if (access_level_ == AccessLevel::READONLY) return refuse("niveau Readonly (0) — montez le rôle RBAC");
  if (m9_addr_ == 0 || connect_addr_ == 0) return refuse("IDs RF non configurés (M9 / Connect)");
  if (user_queue_.size() >= MAX_USER_JOBS) return refuse("file de commandes pleine");
  job.created_ms = esphome::millis();
  user_queue_.push_back(std::move(job));
  publish_command_status("En cours : commande envoyée au M9");
  last_cmd_queued_ = true;
  return true;
}

bool KlereoLocalHub::enqueue_write(uint8_t write_cmd, uint16_t off, const uint8_t *data, size_t len) {
  uint8_t cur[32];
  if (effective_bytes(write_cmd, off, len, cur) && std::memcmp(cur, data, len) == 0) {
    publish_command_status("OK : valeur déjà identique");  // EEPROM wear protection
    return true;
  }
  TxJob job;
  const uint8_t n = static_cast<uint8_t>(len);
  job.body_no_ck = write_cmd == CMD_WRITE_PARAMS ? build_write_params(next_cnt(), static_cast<uint8_t>(off), data, n)
                                                 : build_write_extra_params(next_cnt(), off, data, n);
  return enqueue_tx(std::move(job));
}

bool KlereoLocalHub::enqueue_rmw(uint8_t write_cmd, uint16_t off, size_t len, uint32_t mask, uint32_t bits) {
  uint8_t cur[4] = {};
  if (len > sizeof(cur) || !effective_bytes(write_cmd, off, len, cur)) return refuse("en attente lecture initiale du M9");
  uint32_t value = 0;
  for (size_t i = 0; i < len; ++i) value |= static_cast<uint32_t>(cur[i]) << (8u * i);
  if ((value & mask) == (bits & mask)) {
    publish_command_status("OK : valeur déjà identique");
    return true;
  }
  TxJob job;
  const uint8_t n = static_cast<uint8_t>(len);
  job.body_no_ck = write_cmd == CMD_WRITE_PARAMS ? build_write_params(next_cnt(), static_cast<uint8_t>(off), cur, n)
                                                 : build_write_extra_params(next_cnt(), off, cur, n);
  job.rmw_mask = mask;
  job.rmw_bits = bits & mask;
  return enqueue_tx(std::move(job));
}

// ============================================================================
// Safety bounds (checked on the bytes really written, whatever the entity / action used)
// ============================================================================

struct ParamField {
  uint8_t off;
  uint8_t size;  // 1 = u8, 2 = u16 LE, 4 = f32 LE
  float min;
  float max;
};

static constexpr ParamField PARAM_FIELDS[] = {
    {2, 1, 5.0f, 250.0f},      // VolumeEau (m3)
    {3, 1, 1.0f, 60.0f},       // DebitPompe (m3/h)
    {5, 1, 32.0f, 96.0f},      // MaxFilterTime (quarter hours: 8 to 24 h)
    {6, 4, 0.2f, 5.0f},        // ConsigneChlore (ppm)
    {10, 4, 6.5f, 8.0f},       // ConsignePH
    {14, 4, 500.0f, 850.0f},   // ConsigneRedox (mV)
    {18, 4, 10.0f, 35.0f},     // ConsigneEau (C)
    {22, 4, 100.0f, 2500.0f},  // CleanFilter (mbar)
    {26, 4, -5.0f, 10.0f},     // SeuilHorsGel (C)
    {74, 2, 0.0f, 5000.0f},    // PHMinus_MaxDay (mL)
    {88, 2, 0.0f, 5000.0f},    // ElectroChlore_MaxDay (mL)
    {140, 4, 0.0f, 200.0f},    // ChloreChocOffset (mV)
};

static bool regul_modes_valid(uint16_t modes) {
  static constexpr uint16_t ALLOWED[4] = {0x0017, 0x017F, 0x0007, 0x001F};  // Bit n = value n allowed
  for (int i = 0; i < 4; ++i) {
    if (!((ALLOWED[i] >> ((modes >> (4 * i)) & 0x0Fu)) & 1u)) return false;
  }
  return true;
}

// Returns nullptr when the write is acceptable, otherwise the refusal reason.
const char *KlereoLocalHub::check_param_bounds(uint8_t off, const std::vector<uint8_t> &bytes) const {
  const size_t end = off + bytes.size();
  // Final value of a field touched by this write (a partial write is completed with the cached bytes)
  auto field_bytes = [&](uint8_t f_off, uint8_t f_size, uint8_t *out) {
    const bool full = f_off >= off && static_cast<size_t>(f_off) + f_size <= end;
    if (!effective_bytes(CMD_WRITE_PARAMS, f_off, f_size, out) && !full) return false;
    for (uint8_t i = 0; i < f_size; ++i) {
      if (f_off + i >= off && static_cast<size_t>(f_off) + i < end) out[i] = bytes[f_off + i - off];
    }
    return true;
  };
  auto touched = [&](uint8_t f_off, uint8_t f_size) { return f_off < end && f_off + f_size > off; };

  const bool unrestricted = check_access(access_level_, AccessLevel::BE);
  for (const auto &f : PARAM_FIELDS) {
    if (!touched(f.off, f.size)) continue;
    uint8_t b[4] = {};
    if (!field_bytes(f.off, f.size, b)) return "écriture partielle avant lecture initiale du M9";
    float v = b[0];
    if (f.size == 2) v = static_cast<float>(b[0] | (b[1] << 8));
    if (f.size == 4) std::memcpy(&v, b, sizeof(v));
    if (!std::isfinite(v)) return "valeur non numérique";
    if (!unrestricted && !(v >= f.min && v <= f.max)) return "valeur hors bornes de sécurité";
  }
  if (!unrestricted && touched(130, 2)) {
    uint8_t b[2] = {};
    if (!field_bytes(130, 2, b)) return "écriture partielle avant lecture initiale du M9";
    if (!regul_modes_valid(static_cast<uint16_t>(b[0] | (b[1] << 8)))) return "mode de régulation inconnu";
  }
  return nullptr;
}

const char *KlereoLocalHub::check_extra_bounds(uint8_t off, const std::vector<uint8_t> &bytes) const {
  if (check_access(access_level_, AccessLevel::BE)) return nullptr;
  for (size_t i = 0; i < bytes.size(); ++i) {
    const size_t pos = off + i;
    if ((pos == 17 || pos == 18) && bytes[i] > 100) return "valeur hors bornes (0..100 %)";
    if (pos >= 3 && pos <= 6) {
      // VF1..4Map: speeds in % on a KlereoFlô bus pump, but physical relay numbers on a wired pump
      if (!state_.has_extra_range(1, 1)) return "en attente lecture initiale pompe du M9";
      if (state_.pump_type() != 1u) return "vitesse % réservée aux pompes Bus KlereoFlô";
      if (bytes[i] < 30 || bytes[i] > 120) return "vitesse pompe hors bornes (30..120 %)";
    }
  }
  return nullptr;
}

// ============================================================================
// High-level Command API
// ============================================================================

bool KlereoLocalHub::send_set_out(int out_idx, int mode, int state, bool apply_flags, uint16_t cust_flags,
                                  uint16_t recur_date) {
  if (out_idx < 0 || out_idx > 15) return refuse("index sortie invalide (0..15)");
  // Checked before RBAC: the frame only keeps 4 bits, so mode 21 would reach the M9 as mode 5 (shock)
  if (mode < 0 || mode > 9 || mode == 7) return refuse("mode de sortie invalide (0..6, 8, 9)");
  if (state < 0 || state > 4) return refuse("état de sortie invalide (0..4)");
  const uint8_t out = static_cast<uint8_t>(out_idx);
  const uint8_t m = static_cast<uint8_t>(mode);
  if (!require_level(required_level_for_set_out(out, m))) return false;
  if (m == 5u && !apply_flags) {  // Shock: same frame as the Klereo display
    if (out != 3) return refuse("traitement choc réservé à la sortie désinfectant");
    const auto &o = state_.outs[out];
    if (!o.valid || !o.off_delay_valid) return refuse("état du désinfectant pas encore reçu, réessayez dans quelques minutes");
    if ((o.mode & 0x0Fu) == 5u && (o.flags & kShockRunning) != 0) return refuse("traitement choc déjà en cours");
    // Without the start flag, the M9 only changes the mode: its 24 h timer does not start
    apply_flags = true;
    cust_flags = static_cast<uint16_t>((o.flags & ~kShockRunning) | kShockStart);
    recur_date = o.recur_date;
    state = 0;
  }
  TxJob job;
  job.body_no_ck = build_set_out(next_cnt(), out, m, static_cast<uint8_t>(state), apply_flags, cust_flags, recur_date);
  job.expected_reply_cmd = RESP_SET_OUT_ACK;
  job.expected_rx_raw_len = 168;  // L=69 -> 81*2 = 162 B + margin
  return enqueue_tx(std::move(job));
}

bool KlereoLocalHub::send_output_switch(int out_idx, bool on) {
  if (out_idx < 0 || out_idx > 15) return refuse("index sortie invalide (0..15)");
  const uint8_t out = static_cast<uint8_t>(out_idx);
  uint8_t mode = state_.outs[out].valid ? state_.outs[out].mode & 0x0Fu : 0u;
  auto overlay = [&](const TxJob &job) {  // A mode just chosen but not sent yet counts too
    const auto &b = job.body_no_ck;
    if (b.size() >= 6 && b[3] == CMD_SET_OUT && b[4] == out) mode = b[5] & 0x0Fu;
  };
  if (job_active_) overlay(active_job_);
  for (const auto &job : user_queue_) overlay(job);
  return send_set_out(out_idx, mode == 2u ? 2 : 0, on ? 1 : 0);
}

bool KlereoLocalHub::send_set_auto_off(int out_idx, int minutes) {
  if (out_idx < 0 || out_idx > 15) return refuse("index sortie invalide (0..15)");
  const uint8_t out = static_cast<uint8_t>(out_idx);
  if (!require_level(is_chemical_output(out) ? AccessLevel::PISCINIER : AccessLevel::CLIENT)) return false;
  if (minutes < 2 || minutes > 240) return refuse("minuterie hors bornes (2..240 min)");  // Same as the display

  bool known = state_.outs[out].off_delay_valid;
  int current = state_.outs[out].off_delay;
  auto overlay = [&](const TxJob &job) {
    const auto &b = job.body_no_ck;
    if (b.size() >= 7 && b[3] == CMD_SET_AUTO_OFF && b[4] == out) {
      known = true;
      current = b[5] | (b[6] << 8);
    }
  };
  if (job_active_) overlay(active_job_);
  for (const auto &job : user_queue_) overlay(job);
  if (known && current == minutes) {
    publish_command_status("OK : minuterie déjà identique");
    return true;
  }
  TxJob job;
  job.body_no_ck = build_set_auto_off(next_cnt(), out, static_cast<uint16_t>(minutes));
  return enqueue_tx(std::move(job));
}

bool KlereoLocalHub::send_write_param_f32(int offset, float value) {
  std::vector<uint8_t> bytes(4);
  uint32_t u = 0;
  std::memcpy(&u, &value, sizeof(u));
  for (size_t i = 0; i < 4; ++i) bytes[i] = static_cast<uint8_t>(u >> (8u * i));
  if (!std::isfinite(value)) return refuse("valeur non numérique");
  return send_write_param_raw(offset, bytes);
}

bool KlereoLocalHub::send_write_param_u8(int offset, int value) {
  if (value < 0 || value > 0xFF) return refuse("valeur hors limites (0..255)");
  return send_write_param_raw(offset, {static_cast<uint8_t>(value)});
}

bool KlereoLocalHub::send_write_param_u16(int offset, int value) {
  if (value < 0 || value > 0xFFFF) return refuse("valeur hors limites (0..65535)");
  return send_write_param_raw(offset, {static_cast<uint8_t>(value & 0xFF), static_cast<uint8_t>(value >> 8)});
}

bool KlereoLocalHub::send_set_regul_mode_nibble(int nibble_0_to_3, int value) {
  if (nibble_0_to_3 < 0 || nibble_0_to_3 > 3 || value < 0 || value > 15) return refuse("mode régulation invalide");
  static const AccessLevel kNibbleReq[4] = {
      AccessLevel::CLIENT,     // 0: PoolMode (Confort/Éco/Hivernage)
      AccessLevel::EXPERT,     // 1: TraitMode (Type désinfectant)
      AccessLevel::EXPERT,     // 2: pHMode (Type correcteur pH)
      AccessLevel::PISCINIER,  // 3: HeaterMode (Type chauffage)
  };
  if (!require_level(kNibbleReq[nibble_0_to_3])) return false;
  const uint32_t shift = static_cast<uint32_t>(nibble_0_to_3) * 4u;
  if (!regul_modes_valid(static_cast<uint16_t>(value << shift))) return refuse("mode de régulation inconnu");
  return enqueue_rmw(CMD_WRITE_PARAMS, 130, 2, 0x0Fu << shift, static_cast<uint32_t>(value) << shift);
}

bool KlereoLocalHub::send_write_param_raw(int offset, const std::vector<uint8_t> &bytes) {
  if (bytes.empty() || bytes.size() > 32 || offset < 0 || offset + bytes.size() > 256u) {
    return refuse("plage params invalide (0..255, max 32 octets)");
  }
  const uint8_t off = static_cast<uint8_t>(offset);
  for (size_t i = 0; i < bytes.size(); ++i) {
    if (!require_level(required_level_for_param(static_cast<uint8_t>(off + i)))) return false;
  }
  if (const char *reason = check_param_bounds(off, bytes)) return refuse(reason);
  return enqueue_write(CMD_WRITE_PARAMS, off, bytes.data(), bytes.size());
}

bool KlereoLocalHub::parse_hex_bytes(const std::string &hex, std::vector<uint8_t> &out) {
  out.clear();
  int hi = -1;
  for (char c : hex) {
    if (c == ' ' || c == '\t' || c == ':' || c == '-' || c == ',') continue;
    int v = -1;
    if (c >= '0' && c <= '9') v = c - '0';
    else if (c >= 'a' && c <= 'f') v = 10 + (c - 'a');
    else if (c >= 'A' && c <= 'F') v = 10 + (c - 'A');
    else return false;
    if (hi < 0) {
      hi = v;
    } else {
      out.push_back(static_cast<uint8_t>((hi << 4) | v));
      hi = -1;
    }
  }
  return (hi < 0) && !out.empty();
}

static uint8_t schedule_slot(const uint8_t *slots, uint32_t slot, bool with_speed) {
  if (!with_speed) return (slots[slot / 8u] >> (slot % 8u)) & 1u;
  uint8_t v = 0;
  for (uint32_t k = 0; k < 3u; ++k) {
    const uint32_t bit = slot * 3u + k;
    v |= static_cast<uint8_t>(((slots[bit / 8u] >> (bit % 8u)) & 1u) << k);
  }
  return v;
}

// Same syntax as parse_schedule_spec: "08:00-12:00,14:00-18:15", with ":speed" after each range if with_speed
std::string KlereoLocalHub::format_schedule(const uint8_t *slots, bool with_speed) {
  std::string out;
  uint8_t cur = 0;
  uint32_t start = 0;
  for (uint32_t i = 0; i <= 96; ++i) {
    const uint8_t v = i < 96 ? schedule_slot(slots, i, with_speed) : 0;
    if (v == cur) continue;
    if (cur != 0) {
      char buf[24];
      int n = std::snprintf(buf, sizeof(buf), "%02u:%02u-%02u:%02u", static_cast<unsigned>(start / 4u),
                            static_cast<unsigned>(start % 4u * 15u), static_cast<unsigned>(i / 4u),
                            static_cast<unsigned>(i % 4u * 15u));
      if (with_speed) std::snprintf(buf + n, sizeof(buf) - static_cast<size_t>(n), ":%u", static_cast<unsigned>(cur));
      if (!out.empty()) out += ",";
      out += buf;
    }
    cur = v;
    start = i;
  }
  if (out.empty()) return "Aucune";
  if (out.size() <= 255) return out;
  out.clear();  // Too long for Home Assistant: raw bytes, which can be written back too
  for (size_t i = 0; i < (with_speed ? 36u : 12u); ++i) {
    char hex[3];
    std::snprintf(hex, sizeof(hex), "%02X", slots[i]);
    out += hex;
  }
  return out;
}

bool KlereoLocalHub::filtration_has_speed_schedule() const {
  return state_.has_extra_range(1, 10) ? state_.pump_speed_count() > 1 : state_.plan_vf_valid;
}

bool KlereoLocalHub::send_output_schedule(uint8_t idx, const std::string &spec) {
  if (idx >= kScheduleCount) return refuse("index de plan invalide");
  int plan = kSchedulePlanIdx[idx];
  if (plan == 1) {
    if (!state_.has_extra_range(1, 10)) return refuse("configuration de la pompe pas encore reçue, réessayez dans quelques minutes");
    if (filtration_has_speed_schedule()) plan = 0xFE;
  }
  return send_set_plages_spec(plan, spec);
}

bool KlereoLocalHub::parse_schedule_spec(int plan_idx, const std::string &spec, std::vector<uint8_t> &out) {
  const bool is_vf = (plan_idx == 0xFE);
  const size_t expected_len = is_vf ? 36u : 12u;

  // Trim whitespace
  size_t b = 0, e = spec.size();
  while (b < e && (spec[b] == ' ' || spec[b] == '\t' || spec[b] == '\r' || spec[b] == '\n')) ++b;
  while (e > b && (spec[e - 1] == ' ' || spec[e - 1] == '\t' || spec[e - 1] == '\r' || spec[e - 1] == '\n')) --e;
  std::string s = spec.substr(b, e - b);

  // Empty or "off" / "clear" -> all-zero schedule
  if (s.empty() || s == "off" || s == "OFF" || s == "clear" || s == "none" || s == "Aucune" || s == "aucune") {
    out.assign(expected_len, 0u);
    return true;
  }

  // Human-readable intervals: "08:00-12:00,14:00-18:15" or VF "08:00-12:00:2,14:00-18:00:1"
  if (s.find(':') != std::string::npos && s.find('-') != std::string::npos) {
    out.assign(expected_len, 0u);
    size_t pos = 0;
    while (pos < s.size()) {
      size_t comma = s.find(',', pos);
      std::string item = (comma == std::string::npos) ? s.substr(pos) : s.substr(pos, comma - pos);
      pos = (comma == std::string::npos) ? s.size() : (comma + 1);
      // Trim item
      size_t ib = 0, ie = item.size();
      while (ib < ie && item[ib] == ' ') ++ib;
      while (ie > ib && item[ie - 1] == ' ') --ie;
      item = item.substr(ib, ie - ib);
      if (item.empty()) continue;

      int sh = 0, sm = 0, eh = 0, em = 0, spd = 1, used = 0;
      if (std::sscanf(item.c_str(), "%d:%d-%d:%d%n", &sh, &sm, &eh, &em, &used) < 4) return false;
      if (static_cast<size_t>(used) < item.size()) {
        // Only a speed may follow, and only where it means something
        const std::string rest = item.substr(static_cast<size_t>(used));
        used = 0;
        if (!is_vf || std::sscanf(rest.c_str(), ":%d%n", &spd, &used) < 1 || static_cast<size_t>(used) != rest.size())
          return false;
      }
      if (sh < 0 || sh > 24 || eh < 0 || eh > 24 || sm < 0 || sm >= 60 || em < 0 || em >= 60) return false;
      const int start_min = sh * 60 + sm;
      const int end_min = eh * 60 + em;
      if (start_min >= 1440 || end_min > 1440 || end_min == start_min) return false;
      if (is_vf && (spd < 0 || spd > 4)) return false;

      const int start_slot = start_min / 15;
      int end_slot = (end_min + 14) / 15;
      if (end_min < start_min) end_slot += 96;  // Past midnight: the same schedule applies every day
      for (int s96 = start_slot; s96 < end_slot; ++s96) {
        const int slot = s96 % 96;
        if (!is_vf) {
          out[static_cast<size_t>(slot / 8)] |= static_cast<uint8_t>(1u << (slot % 8));
        } else {
          uint32_t bit = static_cast<uint32_t>(slot) * 3u;
          for (uint32_t k = 0; k < 3u; ++k) {
            uint32_t bpos = bit + k;
            if ((spd >> k) & 1) {
              out[bpos / 8u] |= static_cast<uint8_t>(1u << (bpos % 8u));
            } else {
              out[bpos / 8u] &= static_cast<uint8_t>(~(1u << (bpos % 8u)));
            }
          }
        }
      }
    }
    return true;
  }

  // Raw hex fallback (24 hex chars = 12 B standard, 72 hex chars = 36 B for 0xFE)
  if (!parse_hex_bytes(s, out)) return false;
  return out.size() == expected_len;
}

bool KlereoLocalHub::send_write_param_hex(int offset, const std::string &hex_bytes) {
  std::vector<uint8_t> bytes;
  if (!parse_hex_bytes(hex_bytes, bytes)) return refuse("hex_bytes invalide (1..32 octets hex attendus)");
  return send_write_param_raw(offset, bytes);
}

bool KlereoLocalHub::send_write_extra_hex(int offset, const std::string &hex_bytes) {
  std::vector<uint8_t> bytes;
  if (!parse_hex_bytes(hex_bytes, bytes)) return refuse("hex_bytes invalide (1..32 octets hex attendus)");
  return send_write_extra_raw(offset, bytes);
}

bool KlereoLocalHub::send_set_plages_spec(int plan_idx, const std::string &spec) {
  std::vector<uint8_t> slots;
  if (!parse_schedule_spec(plan_idx, spec, slots)) {
    return refuse("format plages invalide (ex. '08:00-12:00,14:00-18:15' ou 12/36 B hex)");
  }
  return send_set_plages(plan_idx, slots);
}

bool KlereoLocalHub::send_write_extra_u8(int offset, int value) {
  if (value < 0 || value > 0xFF) return refuse("valeur hors limites (0..255)");
  return send_write_extra_raw(offset, {static_cast<uint8_t>(value)});
}

bool KlereoLocalHub::send_set_vf_speed_percent(int speed_1_to_4, int percent_30_to_120) {
  if (speed_1_to_4 < 1 || speed_1_to_4 > 4 || percent_30_to_120 < 30 || percent_30_to_120 > 120) {
    return refuse("vitesse VF (1..4) ou consigne (30..120 %) invalide");
  }
  if (!require_level(AccessLevel::EXPERT)) return false;
  if (!state_.has_extra_range(1, 10)) return refuse("en attente lecture initiale pompe du M9");
  // Critical hardware safety: ExtraParams @2..6 holds % speeds ONLY on Bus KlereoFlô (pump_type == 1).
  // On wired relay pumps (pump_type == 0), those bytes store physical relay indices (0..8)!
  if (state_.pump_type() != 1u) return refuse("vitesse % réservée aux pompes Bus KlereoFlô");
  const uint16_t off = static_cast<uint16_t>((state_.pump_has_contactor() ? 3 : 2) + speed_1_to_4 - 1);
  const uint8_t value = static_cast<uint8_t>(percent_30_to_120);
  return enqueue_write(CMD_WRITE_EXTRA_PARAMS, off, &value, 1);
}

bool KlereoLocalHub::send_write_extra_raw(int offset, const std::vector<uint8_t> &bytes) {
  if (bytes.empty() || bytes.size() > 32 || offset < 0 || offset + bytes.size() > 256u) {
    return refuse("plage ExtraParams invalide (0..255, max 32 octets)");
  }
  const uint8_t off = static_cast<uint8_t>(offset);
  for (size_t i = 0; i < bytes.size(); ++i) {
    if (!require_level(required_level_for_extra_param(static_cast<uint16_t>(off + i)))) return false;
  }
  if (const char *reason = check_extra_bounds(off, bytes)) return refuse(reason);
  return enqueue_write(CMD_WRITE_EXTRA_PARAMS, off, bytes.data(), bytes.size());
}

bool KlereoLocalHub::send_set_vf_function_speed(int func_idx, int speed_0_to_4) {
  if (func_idx < 0 || func_idx > 31 || speed_0_to_4 < 0 || speed_0_to_4 > 4) {
    return refuse("index fonction VF (0..31) ou vitesse (0..4) invalide");
  }
  if (!require_level(required_level_for_vf_function(static_cast<uint8_t>(func_idx)))) return false;
  static const uint8_t reg_offs[4] = {7, 11, 177, 181};
  const uint32_t shift = static_cast<uint32_t>(func_idx % 10) * 3u;
  return enqueue_rmw(CMD_WRITE_EXTRA_PARAMS, reg_offs[func_idx / 10], 4, 0x07u << shift,
                     static_cast<uint32_t>(speed_0_to_4) << shift);
}

bool KlereoLocalHub::send_set_plages(int plan_idx, const std::vector<uint8_t> &slots) {
  if (!((plan_idx >= 0 && plan_idx <= 18) || plan_idx == 0xFE || plan_idx == 0xFF)) {
    return refuse("index de plan invalide (0..18, 254, 255)");
  }
  if (slots.size() != (plan_idx == 0xFE ? 36u : 12u)) return refuse("longueur plages invalide (12 octets, 36 pour 254)");
  const uint8_t plan = static_cast<uint8_t>(plan_idx);
  // Numbering of the schedules, not of the outputs: 2 = hybrid, 3 = disinfectant, 4 = flocculant, 8 = aux 4
  const bool chemical = plan == 2 || plan == 3 || plan == 4;
  if (!require_level(chemical ? AccessLevel::PISCINIER : AccessLevel::CLIENT)) return false;
  if (plan == 0xFE && state_.has_extra_range(1, 10)) {
    for (uint32_t slot = 0; slot < 96; ++slot) {
      if (schedule_slot(slots.data(), slot, true) > state_.pump_speed_count()) return refuse("vitesse absente de cette pompe");
    }
  }
  TxJob job;
  job.body_no_ck = build_set_plages(next_cnt(), plan, slots.data(), static_cast<uint8_t>(slots.size()));
  return enqueue_tx(std::move(job));
}

bool KlereoLocalHub::send_trait_hold(int hours, int target) {
  if (!require_level(AccessLevel::CLIENT)) return false;
  if (hours < 0 || hours > 48) return refuse("durée suspension hors bornes (0..48 h)");
  if (target != 0 && target != 2 && target != 3) return refuse("cible suspension invalide (0, 2 ou 3)");
  TxJob job;
  job.body_no_ck = build_trait_hold(next_cnt(), static_cast<uint8_t>(hours), static_cast<uint8_t>(target));
  return enqueue_tx(std::move(job));
}

void KlereoLocalHub::start_hold(int which, uint8_t hours, uint32_t now) {
  hold_known_[which] = true;
  hold_start_ms_[which] = now;
  hold_running_[which] = hours != 0;
  hold_end_ms_[which] = now + hours * 3600000u;
  publish_hold(which, now);
}

// Hours left, rounded up: 24 just after « 24 », then 23... and 0 at the end
void KlereoLocalHub::publish_hold(int which, uint32_t now) {
  if (!hold_known_[which]) return;
  float hours = 0.0f;
  if (hold_running_[which]) {
    const int32_t left = static_cast<int32_t>(hold_end_ms_[which] - now);
    if (left > 0) {
      hours = static_cast<float>((static_cast<uint32_t>(left) + 3599999u) / 3600000u);
    } else {
      hold_running_[which] = false;
    }
  }
#ifdef USE_NUMBER
  auto *n = which == 0 ? num_trait_hold_ : num_ph_hold_;
  if (n != nullptr && (!n->has_state() || n->state != hours)) n->publish_state(hours);
#endif
}

void KlereoLocalHub::poll_holds(uint32_t now) {
  if (static_cast<int32_t>(now - next_hold_tick_ms_) < 0) return;
  next_hold_tick_ms_ = now + 30000u;
  publish_hold(0, now);
  publish_hold(1, now);
}

// Alert 34 (« Régulation suspendue ou désactivée ») is the only trace of a suspension on the M9 side.
// Without it, nothing is suspended: an unknown value becomes 0, and so does a timer cancelled from the
// display. A fresh timer is kept for 10 min, as the alert list is read again only every few minutes.
void KlereoLocalHub::on_alerts_complete(bool suspended, uint32_t now) {
  if (suspended) return;
  for (int which = 0; which < 2; ++which) {
    if (hold_known_[which] && (!hold_running_[which] || now - hold_start_ms_[which] < 600000u)) continue;
    hold_known_[which] = true;
    hold_running_[which] = false;
    publish_hold(which, now);
  }
}

bool KlereoLocalHub::send_sync_clock() {
  if (!require_level(AccessLevel::CLIENT)) return false;
#ifdef USE_TIME
  if (time_ == nullptr) return refuse("horloge Home Assistant non prête");
  auto now = time_->now();
  if (!now.is_valid()) return refuse("heure Home Assistant non synchronisée");
  uint8_t dow_0_sun = static_cast<uint8_t>((now.day_of_week - 1) % 7);  // ESPHome: 1=Sun..7=Sat -> Klereo: 0=Sun..6=Sat
  TxJob job;
  job.body_no_ck = build_set_clock(next_cnt(), dow_0_sun, now.day_of_month, now.month,
                                   static_cast<uint8_t>(now.year - 2000), now.hour, now.minute, now.second);
  return enqueue_tx(std::move(job));
#else
  return refuse("source horaire non compilée");
#endif
}

bool KlereoLocalHub::send_enable_probe(int probe_idx, bool enabled) {
  if (probe_idx < 0 || probe_idx > 31) return refuse("index sonde invalide (0..31)");
  if (!require_level(required_level_for_installer_sub(0x04))) return false;
  TxJob job;
  job.body_no_ck = build_enable_probe(next_cnt(), static_cast<uint8_t>(probe_idx), enabled);
  return enqueue_tx(std::move(job));
}

bool KlereoLocalHub::send_calibrate_probe(int probe_idx, float ref_value) {
  if (probe_idx < 0 || probe_idx > 31) return refuse("index sonde invalide (0..31)");
  if (!require_level(required_level_for_installer_sub(0x05))) return false;
  if (!std::isfinite(ref_value)) return refuse("valeur non numérique");
  TxJob job;
  job.body_no_ck = build_calibrate_probe(next_cnt(), static_cast<uint8_t>(probe_idx), ref_value);
  return enqueue_tx(std::move(job));
}

bool KlereoLocalHub::send_set_probe_thresholds(int probe_idx, float min_val, float max_val) {
  if (probe_idx < 0 || probe_idx > 31) return refuse("index sonde invalide (0..31)");
  if (!require_level(required_level_for_installer_sub(0x06))) return false;
  if (!std::isfinite(min_val) || !std::isfinite(max_val) || min_val >= max_val) return refuse("seuils invalides (min < max)");
  TxJob job;
  job.body_no_ck = build_set_probe_thresholds(next_cnt(), static_cast<uint8_t>(probe_idx), min_val, max_val);
  return enqueue_tx(std::move(job));
}

// ============================================================================
// M9 USB host commands (all require the virtual key to be confirmed by the M9)
// ============================================================================

static bool check_m9_usb_ready_or_report(KlereoLocalHub *hub, const UsbVirtualKey &key, const KlinkState &st) {
  if (!key.is_supported()) {
    ESP_LOGW(TAG, "USB M9 operation blocked: ESP does not support TinyUSB MSC (ESP32-S3 required)");
    hub->report_command_status("Refusé : stockage USB non supporté sur cet ESP (ESP32-S3 requis)");
    return false;
  }
  if (!key.is_mounted_to_host() || !key.is_host_enumerated()) {
    ESP_LOGW(TAG, "USB M9 operation blocked: ESP32-S3 is not connected/enumerated on M9 USB port");
    hub->report_command_status("Refusé : ESP non branché directement au port USB du M9");
    return false;
  }
  if (!(st.usb_status_valid && st.usb_key_present)) {
    ESP_LOGW(TAG, "USB M9 operation blocked: M9 has not confirmed USB key presence (0x3A)");
    hub->report_command_status("Refusé : clé USB non confirmée par le M9 (branchement USB requis)");
    return false;
  }
  return true;
}

bool KlereoLocalHub::send_usb_backup() {
  if (!check_m9_usb_ready_or_report(this, usb_key_, state_) || !require_level(AccessLevel::ADVANCED)) return false;
  TxJob job;
  job.body_no_ck = build_usb_backup(next_cnt());
  return enqueue_tx(std::move(job));
}

bool KlereoLocalHub::send_usb_restore(uint8_t mode) {
  if (!check_m9_usb_ready_or_report(this, usb_key_, state_) || !require_level(AccessLevel::SAV)) return false;
  TxJob job;
  job.body_no_ck = build_usb_restore(next_cnt(), mode);
  return enqueue_tx(std::move(job));
}

bool KlereoLocalHub::send_delayed_reboot() {
  if (!check_m9_usb_ready_or_report(this, usb_key_, state_) || !require_level(AccessLevel::SAV)) return false;
  TxJob job;
  job.body_no_ck = build_delayed_reboot(next_cnt());
  return enqueue_tx(std::move(job));
}

// ============================================================================
// Background reads: standalone polling & USB status
// ============================================================================

void KlereoLocalHub::process_standalone_poll() {
  if (job_active_ || !user_queue_.empty() || !background_queue_.empty()) return;
  if (m9_addr_ == 0 || connect_addr_ == 0) return;
  uint32_t now = esphome::millis();
  if (static_cast<int32_t>(now - next_poll_ms_) < 0) return;

  // Build active probe & output candidate lists (narrowed automatically once M9 hardware profile is known)
  static const uint8_t kAllProbes[] = {16, 17, 18, 1, 5, 6, 7, 8, 11, 15, 0, 2, 3, 4, 9, 10, 12, 13, 14, 19, 20, 21, 22, 23, 24};
  static const uint8_t kAllOuts[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 15};

  uint8_t probes[sizeof(kAllProbes)];
  size_t n_probes = 0;
  for (uint8_t p : kAllProbes) {
    if (!hw_profile_.valid || hw_profile_.probes_mask == 0 || ((hw_profile_.probes_mask & (1u << p)) != 0)) {
      probes[n_probes++] = p;
    }
  }
  uint8_t outs[sizeof(kAllOuts)];
  size_t n_outs = 0;
  for (uint8_t o : kAllOuts) {
    if (!hw_profile_.valid || hw_profile_.outs_mask == 0 || ((hw_profile_.outs_mask & (1u << o)) != 0)) {
      outs[n_outs++] = o;
    }
  }

  // Full cycle: active probes -> active outputs -> 8x32B params (0..255) -> 5 ExtraParams blocks -> 4 of the 16 alerts
  const size_t step_outs = n_probes;
  const size_t step_params = step_outs + n_outs;
  const size_t step_extra = step_params + 8u;
  const size_t step_alert = step_extra + 5u;
  const size_t total_steps = step_alert + 4u;

  if (poll_step_ >= total_steps) poll_step_ = 0;
  const size_t s = poll_step_;
  poll_step_ = static_cast<uint16_t>((s + 1u) % total_steps);

  TxJob job;
  job.retries_left = 1;

  if (s < step_outs) {
    job.body_no_ck = build_read_probe_val(next_cnt(), probes[s]);
    job.expected_reply_cmd = RESP_PROBE_VAL;
    job.expected_rx_raw_len = 84;
  } else if (s < step_params) {
    job.body_no_ck = build_read_out(next_cnt(), outs[s - step_outs]);
    job.expected_reply_cmd = RESP_OUT;
    job.expected_rx_raw_len = 84;
  } else if (s < step_extra) {
    uint8_t off = static_cast<uint8_t>((s - step_params) * 32u);
    job.body_no_ck = build_read_params(next_cnt(), off, 32u);
    job.expected_reply_cmd = RESP_PARAMS;
    job.expected_rx_raw_len = 108;
  } else if (s < step_alert) {
    static const uint16_t kExtraOff[5] = {0x0000, 0x005B, 0x006B, 0x00B1, 0x0500};
    static const uint8_t kExtraLen[5] = {24, 16, 22, 16, 20};
    static const uint8_t kExtraRx[5] = {96, 80, 92, 80, 90};
    size_t ei = s - step_extra;
    job.body_no_ck = build_read_extra_params(next_cnt(), kExtraOff[ei], kExtraLen[ei]);
    job.expected_reply_cmd = RESP_EXTRA_PARAMS;
    job.expected_rx_raw_len = kExtraRx[ei];
  } else {
    job.body_no_ck = build_read_alert(next_cnt(), alert_poll_idx_);
    alert_poll_idx_ = (alert_poll_idx_ + 1u) & 0x0Fu;
    job.expected_reply_cmd = RESP_ALERT;
    job.expected_rx_raw_len = 66;
  }

  job.background = true;
  job.created_ms = now;
  // Pace polling at 0.7 % duty cycle: the remainder of the 1 % budget stays available for user commands
  next_poll_ms_ = now + std::max<uint32_t>(2500u, klink_airtime_ms(raw_len_for_body(job.body_no_ck.size())) * 1000u / 7u);
  background_queue_.push_back(std::move(job));
}

void KlereoLocalHub::poll_usb_status(uint32_t now) {
  if (!usb_key_.is_supported()) return;
  const bool enumerated = usb_key_.is_host_enumerated();
  const bool was_ready = is_usb_ready_for_m9();
  if (enumerated != usb_was_enumerated_) {
    usb_was_enumerated_ = enumerated;
    next_usb_poll_ms_ = now + 2000u;  // Leave the M9 some time to scan the key
#ifdef USE_TEXT_SENSOR
    if (ts_usb_status_ != nullptr) ts_usb_status_->publish_state(usb_key_.summary_string());
#endif
  }
  if (state_.usb_status_valid && (!enumerated || now - usb_status_ms_ > 180000u)) {
    state_.usb_status_valid = false;
#ifdef USE_BINARY_SENSOR
    if (was_ready && bs_usb_connected_m9_ != nullptr) bs_usb_connected_m9_->publish_state(false);
#endif
  }
  if (!enumerated || discovery_mode_ || !check_access(access_level_, AccessLevel::CLIENT) || m9_addr_ == 0 ||
      connect_addr_ == 0 || static_cast<int32_t>(now - next_usb_poll_ms_) < 0) {
    return;
  }
  next_usb_poll_ms_ = now + (is_usb_ready_for_m9() ? 60000u : 10000u);
  TxJob job;
  job.body_no_ck = build_usb_status(next_cnt(), 0);
  job.expected_reply_cmd = RESP_USB_STATUS;
  job.expected_rx_raw_len = 60;
  job.retries_left = 1;
  job.background = true;
  job.created_ms = now;
  background_queue_.push_back(std::move(job));
}

// Electrolyser (P117/P124), then the sensor boards until one answers (P118, P128, P138)
static constexpr uint8_t VERSION_MODULES[] = {117, 118, 128, 138};

void KlereoLocalHub::poll_module_versions(uint32_t now) {
  if (discovery_mode_ || !link_state_ || !check_access(access_level_, AccessLevel::CLIENT) || connect_addr_ == 0) return;
  if (!module_poll_armed_) {
    module_poll_armed_ = true;
    next_module_poll_ms_ = now + 30000u;
  }
  if (static_cast<int32_t>(now - next_module_poll_ms_) < 0 || job_active_ || !background_queue_.empty()) return;

  if (module_step_ == 0) {
    module_empty_replies_ = 0;
    module_round_hit_ = false;
    module_sensor_hit_ = false;
  }
  const size_t module = module_step_ / 2u;
  if (module >= sizeof(VERSION_MODULES) || module_sensor_hit_) {
    module_step_ = 0;
    next_module_poll_ms_ = now + (module_round_hit_ ? 86400000u : 3600000u);
    if (sensor_board_ver_.empty() && !no_sensor_board_ && module_empty_replies_ >= 2u * sizeof(VERSION_MODULES) - 2u) {
      no_sensor_board_ = true;  // The text sensor is hidden from the next boot
      save_installed_versions_to_nvs();
    }
    return;
  }
  module_step_++;
  next_module_poll_ms_ = now + 1500u;  // Leaves the M9 some time to query the module
  TxJob job;
  job.body_no_ck = build_read_module_version(next_cnt(), VERSION_MODULES[module]);
  job.expected_reply_cmd = RESP_MODULE_VERSION;
  job.expected_rx_raw_len = 94;
  job.retries_left = 2;
  job.background = true;
  job.created_ms = now;
  background_queue_.push_back(std::move(job));
}

void KlereoLocalHub::poll_m9_clock(uint32_t now) {
#if defined(USE_TIME) && defined(USE_SENSOR)
  if (s_clock_offset_ == nullptr || time_ == nullptr) return;
  if (discovery_mode_ || !link_state_ || !check_access(access_level_, AccessLevel::CLIENT) || connect_addr_ == 0) return;
  if (!clock_poll_armed_) {
    clock_poll_armed_ = true;
    next_clock_poll_ms_ = now + 45000u;
  }
  if (static_cast<int32_t>(now - next_clock_poll_ms_) < 0 || job_active_ || !background_queue_.empty()) return;
  if (!time_->now().is_valid()) return;
  next_clock_poll_ms_ = now + 600000u;  // Postponed to 6 h by the answer
  TxJob job;
  job.body_no_ck = build_read_clock(next_cnt());
  job.expected_reply_cmd = RESP_CLOCK;
  job.expected_rx_raw_len = 56;
  job.retries_left = 2;
  job.background = true;
  job.created_ms = now;
  background_queue_.push_back(std::move(job));
#else
  (void) now;
#endif
}

void KlereoLocalHub::on_m9_clock() {
  next_clock_poll_ms_ = esphome::millis() + 6u * 3600000u;
  clock_poll_armed_ = true;
#if defined(USE_TIME) && defined(USE_SENSOR)
  if (s_clock_offset_ == nullptr || time_ == nullptr) return;
  const auto t = time_->now();
  if (!t.is_valid()) return;
  M9Clock ref;
  ref.year = static_cast<uint8_t>(t.year - 2000);
  ref.month = t.month;
  ref.day = t.day_of_month;
  ref.hour = t.hour;
  ref.minute = t.minute;
  ref.second = t.second;
  s_clock_offset_->publish_state(clock_difference_s(state_.clock, ref));
#endif
}

void KlereoLocalHub::on_module_version(const ModuleVersion &v) {
  if (v.board == 0) {
    if (module_step_ > 2) module_empty_replies_++;  // Sensor boards only
    return;
  }
  std::string *known = nullptr;
  if ((v.board == 117 || v.board == 124) && v.index == 0) known = &electrolyser_ver_;
  if (v.board == 118 || v.board == 128 || v.board == 138) known = &sensor_board_ver_;
  if (known == nullptr) return;
  module_round_hit_ = true;
  if (known == &sensor_board_ver_ && module_step_ % 2u == 0) module_sensor_hit_ = true;  // Both questions asked
  if (*known == v.text) return;
  *known = v.text;
  if (known == &sensor_board_ver_) no_sensor_board_ = false;
  ESP_LOGI(TAG, "Module version: %s", v.text.c_str());
  save_installed_versions_to_nvs();
  publish_module_versions();
}

void KlereoLocalHub::publish_module_versions() {
#ifdef USE_TEXT_SENSOR
  if (ts_electrolyser_ver_ != nullptr && !electrolyser_ver_.empty()) ts_electrolyser_ver_->publish_state(electrolyser_ver_);
  if (ts_sensor_board_ver_ != nullptr && !sensor_board_ver_.empty()) ts_sensor_board_ver_->publish_state(sensor_board_ver_);
#endif
}

uint32_t KlereoLocalHub::tx_airtime_last_hour_ms() { return duty_.used_ms(esphome::millis()); }

}  // namespace klereo_local
}  // namespace esphome
