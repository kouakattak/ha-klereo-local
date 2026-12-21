#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <vector>

#include "esphome/core/hal.h"
#include "klereo_local.h"

using namespace esphome;
using namespace esphome::klereo_local;

static constexpr uint32_t MOCK_M9_ADDR = 0xAABBCCu;
static constexpr uint32_t MOCK_CONNECT_ADDR = 0x112233u;
static constexpr uint32_t MOCK_DISPLAY_ADDR = 0xDDEEFFu;

static void write_f32_le(uint8_t *p, float v) {
  uint32_t u = 0;
  std::memcpy(&u, &v, sizeof(u));
  p[0] = static_cast<uint8_t>(u & 0xFFu);
  p[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
  p[2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
  p[3] = static_cast<uint8_t>((u >> 24) & 0xFFu);
}

static float read_f32_le(const uint8_t *p) {
  uint32_t u = static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
               (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
  float f = 0.0f;
  std::memcpy(&f, &u, sizeof(f));
  return f;
}

static void write_u16_le(uint8_t *p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFu);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

// ============================================================================
// Virtual Klereo Kompact M9 pool controller emulator (authentic wire format)
// ============================================================================
static void write_u32_le(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}

// 0x96 does not store the (state << 4) | mode byte as is: mode bits 0..2, state in bits 3..5, mode bit 3 in b[7]
static void put_out_mode(uint8_t *b, uint8_t mode_state) {
  b[5] = static_cast<uint8_t>((mode_state & 0x07u) | ((mode_state >> 4) << 3));
  b[7] = static_cast<uint8_t>(0x40u | ((mode_state & 0x08u) << 4));
}

class VirtualKlereoM9 {
 public:
  std::map<uint8_t, uint8_t> module_boards;  // Module asked -> board fitted
  std::set<uint8_t> module_asked;
  int module_queries = 0;
  int clock_queries = 0;
  uint32_t status = 0;
  struct Alert { uint8_t code = 0, param = 0; uint16_t time = 0; };
  Alert alerts[16];
  VirtualKlereoM9() {
    std::memset(params, 0, sizeof(params));
    std::memset(extra, 0, sizeof(extra));
    std::memset(pmp, 0, sizeof(pmp));
    std::memset(out_mode, 0, sizeof(out_mode));
    std::memset(out_flags, 0, sizeof(out_flags));

    for (auto &v : probe_vals) v = -1000.0f;
    probe_vals[1] = 22.0f;   // Air temp
    probe_vals[6] = 80.0f;   // pH tank
    probe_vals[7] = 65.0f;   // Chlorine tank
    probe_vals[8] = 100.0f;  // Cover closed (%)
    probe_vals[16] = 27.5f;  // Water temp
    probe_vals[17] = 7.25f;  // pH
    probe_vals[18] = 710.0f; // Redox

    // Initial realistic M9 EEPROM params
    write_f32_le(params + 10, 7.3f);    // ConsignePH
    write_f32_le(params + 14, 700.0f);  // ConsigneRedox
    write_f32_le(params + 18, 28.0f);   // ConsigneEau

    // VF pump config (KlereoFlo + contactor + 45/70/100/100%)
    extra[1] = 0x0C;   // VFOutsCount: pump type=1 (KlereoFlo), 4 speeds
    extra[2] = 0x01;   // VF0Map: contactor
    extra[3] = 45;     // VF1 = 45%
    extra[4] = 70;     // VF2 = 70%
    extra[5] = 100;    // VF3 = 100%
    extra[6] = 100;    // VF4 = 100%
    extra[10] = 0x80;  // VFSpeed1 bit 31 -> contactor enabled!
    extra[18] = 80;    // Display brightness = 80%

    // Real-time PMP telemetry (0x0500..0x0513): watts @+4, rpm @+6
    write_u16_le(pmp + 4, 420);
    write_u16_le(pmp + 6, 2100);
  }

  std::vector<uint8_t> make_probe_reply(uint8_t cnt, uint8_t probe_idx) const {
    // 0x89: L=27 -> arglen=22 -> body_no_ck len = 26
    std::vector<uint8_t> body(26, 0);
    body[0] = KLINK_KIND_RESP;
    body[1] = cnt;
    body[2] = 22;
    body[3] = RESP_PROBE_VAL;
    body[4] = probe_idx;
    float v = (probe_idx < 32) ? probe_vals[probe_idx] : -1000.0f;
    write_f32_le(body.data() + 8, v);
    write_f32_le(body.data() + 16, v);
    write_f32_le(body.data() + 22, v);
    return body;
  }

  std::vector<uint8_t> make_set_out_ack(uint8_t cnt) const {
    // 0xAE: L=69 -> arglen=64 -> body_no_ck len = 68 (16 x 4 B)
    std::vector<uint8_t> body(68, 0);
    body[0] = KLINK_KIND_RESP;
    body[1] = cnt;
    body[2] = 64;
    body[3] = RESP_SET_OUT_ACK;
    for (uint8_t i = 0; i < 16; ++i) {
      uint8_t *e = body.data() + 4 + i * 4;
      write_u16_le(e, out_flags[i]);
      e[2] = i;
      e[3] = out_mode[i] | 0x80u;
    }
    return body;
  }

  // Handle a decoded K-Link request frame from Connect/Bridge and build raw reply bytes (after sync word)
  std::vector<uint8_t> handle_request(const Frame &req) {
    rx_requests.push_back(req);
    if (drop_next_tx_count > 0) {
      drop_next_tx_count--;
      return {};  // Simulate RF packet loss
    }
    if (req.dst != MOCK_M9_ADDR) {
      return {};
    }

    std::vector<uint8_t> body;
    switch (req.cmd) {
      case CMD_READ_PROBE_VAL: {
        uint8_t idx = (req.arglen >= 1) ? req.body[4] : 0;
        body = make_probe_reply(req.cnt, idx);
        break;
      }
      case CMD_READ_PARAMS: {
        uint8_t off = (req.arglen >= 2) ? req.body[4] : 0;
        uint8_t cnt = (req.arglen >= 2) ? req.body[5] : 0;
        if (static_cast<uint16_t>(off) + cnt > 256u) cnt = static_cast<uint8_t>(256u - off);
        body = {KLINK_KIND_RESP, req.cnt, static_cast<uint8_t>(2 + cnt), RESP_PARAMS, off, cnt};
        for (uint8_t i = 0; i < cnt; ++i) body.push_back(params[off + i]);
        break;
      }
      case CMD_WRITE_PARAMS: {
        if (req.arglen >= 3) {
          uint8_t off = req.body[4];
          uint8_t cnt = req.body[5];
          for (uint8_t i = 0; i < cnt && (static_cast<uint16_t>(off) + i) < 256u && (6 + i) < req.body_len - 1; ++i) {
            params[off + i] = req.body[6 + i];
          }
        }
        body = {KLINK_KIND_RESP, req.cnt, 0, RESP_ACK_OK};
        break;
      }
      case CMD_READ_EXTRA_PARAMS: {
        uint16_t off =
            (req.arglen >= 3) ? (static_cast<uint16_t>(req.body[4]) | (static_cast<uint16_t>(req.body[5]) << 8)) : 0;
        uint8_t cnt = (req.arglen >= 3) ? req.body[6] : 0;
        body = {KLINK_KIND_RESP, req.cnt, static_cast<uint8_t>(3 + cnt), RESP_EXTRA_PARAMS,
                static_cast<uint8_t>(off & 0xFF), static_cast<uint8_t>(off >> 8), cnt};
        for (uint8_t i = 0; i < cnt; ++i) {
          uint16_t pos = static_cast<uint16_t>(off + i);
          if (pos < 256u) body.push_back(extra[pos]);
          else if (pos >= 0x0500u && pos < 0x0514u) body.push_back(pmp[pos - 0x0500u]);
          else body.push_back(0);
        }
        break;
      }
      case CMD_WRITE_EXTRA_PARAMS: {
        if (req.arglen >= 4) {
          uint16_t off = static_cast<uint16_t>(req.body[4]) | (static_cast<uint16_t>(req.body[5]) << 8);
          uint8_t cnt = req.body[6];
          for (uint8_t i = 0; i < cnt && (off + i) < 256u && (7 + i) < req.body_len - 1; ++i) {
            extra[off + i] = req.body[7 + i];
          }
        }
        body = {KLINK_KIND_RESP, req.cnt, 0, RESP_ACK_OK};
        break;
      }
      case CMD_READ_OUT: {
        uint8_t idx = (req.arglen >= 1) ? req.body[4] : 0;
        body.assign(26, 0);
        body[0] = KLINK_KIND_RESP;
        body[1] = req.cnt;
        body[2] = 22;
        body[3] = RESP_OUT;
        body[4] = idx;
        if (idx < 16) {
          put_out_mode(body.data(), out_mode[idx]);
          write_u16_le(body.data() + 8, out_flags[idx]);
          body[6] = out_map_byte[idx];
          if (idx == 3) write_u16_le(body.data() + 22, 0x1234);
        }
        break;
      }
      case CMD_SET_PLAGES:
        plans[req.body[4]].assign(req.body + 5, req.body + 4 + req.arglen);
        body = {KLINK_KIND_RESP, req.cnt, 0, RESP_ACK_OK};
        break;
      case CMD_READ_PLAN: {
        const uint8_t idx = (req.body[4] == 1 && plans.count(0xFE)) ? 0xFE : req.body[4];
        const auto &p = plans[idx];
        body = {KLINK_KIND_RESP, req.cnt, static_cast<uint8_t>(p.size() + 1), RESP_PLAN, idx};
        body.insert(body.end(), p.begin(), p.end());
        break;
      }
      case CMD_SET_OUT: {
        if (req.arglen >= 3) {
          uint8_t idx = req.body[4];
          // Real wire format: body[5] = (state << 4) | mode, body[6] = 0xC0 / 0x80 flags selector
          uint8_t mode_state = req.body[5];
          if (idx < 16) {
            out_mode[idx] = mode_state;
            if (idx == 3 && (mode_state & 0x0Fu) == 5u) {  // Shock: only starts on its flag
              out_flags[3] = static_cast<uint16_t>(req.body[7] | (req.body[8] << 8));
              shock_recur = static_cast<uint16_t>((req.body[9] << 8) | req.body[10]);
              if (req.body[6] == 0x80 && (out_flags[3] & kShockStart)) {
                out_flags[3] = static_cast<uint16_t>((out_flags[3] & ~kShockStart) | kShockRunning);
                out_mode[3] = 0x15;
                shocks_started++;
              }
              body = make_set_out_ack(req.cnt);
              break;
            }
            // Real M9: state 2 (auto) selects the mode and leaves the output as it is
            if ((mode_state >> 4) != 2) out_flags[idx] = ((mode_state >> 4) != 0) ? 0x0001u : 0x0000u;
          }
        }
        body = make_set_out_ack(req.cnt);
        break;
      }
      case CMD_READ_ALERT: {
        uint8_t idx = (req.arglen >= 1) ? req.body[4] : 0;
        body.assign(17, 0);
        body[0] = KLINK_KIND_RESP;
        body[1] = req.cnt;
        body[2] = 13;
        body[3] = RESP_ALERT;
        body[4] = idx;
        if (idx < 16) {
          body[5] = alerts[idx].code;
          body[7] = alerts[idx].param;
          write_u16_le(body.data() + 13, alerts[idx].time);
          body[15] = 26;
        }
        break;
      }
      case CMD_KEEPALIVE: {
        body.assign(34, 0);
        body[0] = KLINK_KIND_RESP;
        body[1] = req.cnt;
        body[2] = 30;
        body[3] = RESP_SESSION;
        // Fictitious versions: P119 213A boot 311 / P120 210B boot 311
        std::memcpy(&body[4], "\x77\xD5\x41\x37\x78\xD2\x42\x37", 8);
        body[12] = 0xAA;
        body[13] = 0xBB;
        body[14] = 0xCC;
        body[15] = 0xDD;
        body[16] = 0xEE;
        body[17] = 0xFF;
        body[18] = 0x11;
        body[19] = 0x22;
        body[20] = 0x33;
        write_u32_le(body.data() + 21, status);
        break;
      }
      case CMD_READ_MODULE_VERSION: {  // Cached value first, then the module is asked (as the real M9 does)
        const uint8_t module = req.body[4];
        module_queries++;
        body.assign(31, 0);
        body[0] = KLINK_KIND_RESP; body[1] = req.cnt; body[2] = 27; body[3] = RESP_MODULE_VERSION;
        if (module_asked.count(module) != 0 && module_boards.count(module) != 0) {
          const uint8_t rec[7] = {module_boards[module], 'A', 11, 3, 13, 2, 'B'};
          std::memcpy(&body[4], rec, sizeof(rec));
        }
        module_asked.insert(module);
        break;
      }
      case CMD_READ_CLOCK: {  // Friday 18/12/2026 23:35:06
        clock_queries++;
        body = {KLINK_KIND_RESP, req.cnt, 8, RESP_CLOCK, 5, 18, 12, 26, 23, 35, 6, 27};
        break;
      }
      case CMD_USB_STATUS: {
        body = {KLINK_KIND_RESP, req.cnt, 9, RESP_USB_STATUS, 0, usb_key_seen, 0, 0, 0, 0, 0, 0, 0};
        break;
      }
      case CMD_TRAIT_HOLD:
        last_hold.assign(req.body, req.body + 4 + req.arglen);
        [[fallthrough]];
      case CMD_SET_CLOCK:
      case CMD_SET_AUTO_OFF:
      case CMD_INSTALLER_CFG:
      case CMD_WRITE_PROBE_CFG: {
        body = {KLINK_KIND_RESP, req.cnt, 0, RESP_ACK_OK};
        break;
      }
      default:
        body = {KLINK_KIND_RESP, req.cnt, 0, RESP_ACK_ERR};
        break;
    }

    return encode_tx_after_sync(MOCK_M9_ADDR, req.src, body.data(), body.size(), 0x0000);
  }

  uint8_t params[256];
  uint8_t extra[256];
  uint8_t pmp[20];
  float probe_vals[32];
  std::map<uint8_t, std::vector<uint8_t>> plans;
  uint8_t out_mode[16];
  uint16_t out_flags[16];
  uint8_t out_map_byte[16] = {};  // 0x96 b[6]: map bits 0..4, running speed bits 5..7
  uint16_t shock_recur = 0;
  int shocks_started = 0;
  std::vector<uint8_t> last_hold;
  int drop_next_tx_count = 0;
  uint8_t usb_key_seen = 0;
  std::vector<Frame> rx_requests;
};

// ============================================================================
// Mock SX1262 Radio wired to VirtualKlereoM9
// ============================================================================
class MockSx1262Radio : public IKlinkRadio {
 public:
  explicit MockSx1262Radio(VirtualKlereoM9 &m9) : m9_(m9) {}

  void configure(const Sx1262Config &cfg) override { cfg_ = cfg; }
  bool begin() override {
    started = true;
    begin_count++;
    if (!fail_begin) healthy = true;
    return !fail_begin;
  }
  // Real timing of passive reception: frames on air, 15625 sym/s, window of 240 bytes starting on a sync word.
  // The byte stream starts when the first frame is added; each frame is at its sync word offset.
  void air_frame(uint32_t sync_end_ms, const std::vector<uint8_t> &raw) {
    if (air_.empty()) air_start_ms_ = esphome::millis();
    const size_t pos = sync_end_ms * 125u / 64u;
    if (air_.size() < pos + raw.size() + 400) air_.resize(pos + raw.size() + 400, 0xA5);
    for (size_t i = 0; i < 4; ++i) {
      if (pos >= 8) air_[pos - 8 + i] = 0x55;
      if (pos >= 4) air_[pos - 4 + i] = KLINK_SYNC_WORD[i];
    }
    std::copy(raw.begin(), raw.end(), air_.begin() + static_cast<long>(pos));
    air_syncs_.push_back(pos);
  }
  size_t air_pos() const { return (esphome::millis() - air_start_ms_) * 125u / 64u; }
  // Bytes captured in the current window, -1 before the sync word
  int air_captured() const {
    if (air_.empty() || active_rx_ || !in_rx) return -1;
    for (size_t s : air_syncs_) {
      if (s < air_armed_ + 5) continue;  // Part of the preamble and the sync word must still be ahead
      if (air_pos() < s) return -1;
      air_window_ = s;
      return static_cast<int>(std::min<size_t>(air_pos() - s, 240));
    }
    return -1;
  }

  bool start_rx(uint8_t expected_len, uint32_t timeout_ms) override {
    in_rx = true;
    if (!air_.empty()) air_armed_ = air_pos();
    tx_done_ = false;
    active_rx_ = timeout_ms != 0;  // Passive reception is continuous (timeout 0)
    if (active_rx_) {
      last_rx_timeout_ms = timeout_ms;
      // Enforce realistic 15625 sym/s airtime and buffer length
      if (timeout_ms < klink_airtime_ms(reply_.size())) reply_.clear();
      if (reply_.size() > expected_len) reply_.resize(expected_len);
    }
    return true;
  }
  void set_standby() override { in_rx = false; }
  void set_fs() override { in_rx = false; }

  uint16_t get_irq_status() override {
    if (tx_done_) return Sx1262Fsk::IRQ_TX_DONE;
    if (active_rx_) return reply_.empty() ? 0 : Sx1262Fsk::IRQ_RX_DONE;
    if (air_captured() >= 0) return air_captured() == 240 ? Sx1262Fsk::IRQ_RX_DONE : Sx1262Fsk::IRQ_SYNC_WORD_VALID;
    return rx_queue_.empty() ? 0 : Sx1262Fsk::IRQ_RX_DONE;
  }
  void clear_irq_status(uint16_t) override {}
  bool dio1_high() const override { return tx_done_ || air_captured() >= 0 || (active_rx_ ? !reply_.empty() : !rx_queue_.empty()); }

  bool read_rx_buffer(uint8_t *out, uint8_t len, uint8_t offset = 0) override {
    if (air_captured() >= 0 || (!air_.empty() && !active_rx_)) {
      const int n = air_captured();
      for (int i = 0; i < n; ++i) chip_buf_[i] = air_[air_window_ + static_cast<size_t>(i)];
      std::memcpy(out, chip_buf_ + offset, len);  // Beyond n: what an older frame left there
      return true;
    }
    std::vector<uint8_t> pkt;
    if (active_rx_) {
      pkt = reply_;
      reply_.clear();
    } else {
      if (rx_queue_.empty()) return false;
      pkt = rx_queue_.front();
      rx_queue_.pop_front();
    }
    std::memset(out, 0, len);
    for (size_t i = 0; i < len && (offset + i) < pkt.size(); ++i) {
      out[i] = pkt[offset + i];
    }
    return true;
  }

  int8_t get_packet_rssi() override { return last_rssi; }
  int8_t get_rssi_inst() override {
    if (noise_peak_every > 0 && ++rssi_reads_ % noise_peak_every == 0) return -62;
    return channel_busy ? -50 : noise_rssi;
  }
  bool is_healthy() const override { return healthy; }

  bool start_tx(const uint8_t *tx_raw, uint8_t tx_len) override {
    tx_count++;
    active_rx_ = false;
    tx_done_ = true;
    reply_.clear();
    tx_airtime_total_ms += klink_airtime_ms(tx_len);
    Frame req;
    if (decode_raw_after_sync(tx_raw, tx_len, req)) reply_ = m9_.handle_request(req);
    if (corrupt_reply_cnt && !reply_.empty()) {
      // Valid frame, but answering somebody else's request
      Frame r;
      assert(decode_raw_after_sync(reply_.data(), reply_.size(), r));
      r.body[1]++;
      reply_ = encode_tx_after_sync(r.src, r.dst, r.body, r.body_len - 1u, 0x0000);
    }
    return true;
  }

  void inject_rx_raw(const std::vector<uint8_t> &raw, int8_t rssi = -63) {
    last_rssi = rssi;
    rx_queue_.push_back(raw);
  }

  // Combine Connect query + bit-shifted M9 reply into one realistic RX buffer
  static std::vector<uint8_t> make_bitshifted_pair(const std::vector<uint8_t> &q_raw, const std::vector<uint8_t> &r_raw,
                                                   unsigned shift_bits = 5) {
    std::vector<uint8_t> bits;
    auto push_bytes = [&](const uint8_t *d, size_t n) {
      for (size_t i = 0; i < n; ++i)
        for (int b = 7; b >= 0; --b) bits.push_back((d[i] >> b) & 1u);
    };
    push_bytes(q_raw.data(), q_raw.size());
    for (unsigned i = 0; i < 16 + shift_bits; ++i) bits.push_back(i & 1u);
    push_bytes(KLINK_SYNC_WORD, 4);
    push_bytes(r_raw.data(), r_raw.size());
    while (bits.size() % 8 != 0) bits.push_back(0);
    std::vector<uint8_t> buf(bits.size() / 8, 0);
    for (size_t i = 0; i < bits.size(); ++i) {
      if (bits[i]) buf[i >> 3] |= static_cast<uint8_t>(1u << (7u - (i & 7u)));
    }
    return buf;
  }

  Sx1262Config cfg_;
  bool started = false;
  bool fail_begin = false;
  bool in_rx = false;
  bool channel_busy = false;
  bool healthy = true;
  bool corrupt_reply_cnt = false;
  int8_t noise_rssi = -110;
  int noise_peak_every = 0;  // Isolated noise peaks
  int rssi_reads_ = 0;
  uint32_t tx_airtime_total_ms = 0;
  int8_t last_rssi = -63;
  int tx_count = 0;
  int begin_count = 0;
  uint32_t last_rx_timeout_ms = 0;

 private:
  VirtualKlereoM9 &m9_;
  std::deque<std::vector<uint8_t>> rx_queue_;
  std::vector<uint8_t> reply_;
  bool tx_done_ = false;
  bool active_rx_ = false;
  std::vector<uint8_t> air_;
  std::vector<size_t> air_syncs_;
  uint32_t air_start_ms_ = 0;
  size_t air_armed_ = 0;
  mutable size_t air_window_ = 0;
  uint8_t chip_buf_[256] = {};
};

// Run the hub like ESPHome does: one loop() every few milliseconds.
static void run_for(KlereoLocalHub &hub, uint32_t ms, uint32_t step_ms = 5) {
  for (uint32_t t = 0; t < ms; t += step_ms) {
    advance_mock_millis(step_ms);
    hub.loop();
  }
}

static std::vector<uint8_t> query_m9(VirtualKlereoM9 &m9, const std::vector<uint8_t> &q_body) {
  auto q_raw = encode_tx_after_sync(MOCK_CONNECT_ADDR, MOCK_M9_ADDR, q_body.data(), q_body.size(), 0x0043);
  Frame q;
  assert(decode_raw_after_sync(q_raw.data(), q_raw.size(), q));
  return m9.handle_request(q);
}

// ============================================================================
// Scenario 1: Discovery Mode (0 TX guaranteed + bit-shifted Q+R + 0xAD table)
// ============================================================================
static void test_discovery_mode_zero_tx() {
  set_mock_millis(1000);
  VirtualKlereoM9 m9;
  MockSx1262Radio radio(m9);
  KlereoLocalHub hub;
  text_sensor::TextSensor ts_discovery;
  binary_sensor::BinarySensor bs_link;

  hub.set_radio_override(&radio);
  hub.set_discovery_mode(true);
  hub.set_access_level(AccessLevel::SAV);
  hub.set_discovery_text_sensor(&ts_discovery);
  hub.set_link_ok_binary_sensor(&bs_link);
  hub.setup();
  assert(!hub.is_failed());
  assert(radio.started && radio.in_rx);

  // Inject bit-shifted Connect -> M9 keepalive query + 0xAD pairing reply
  std::vector<uint8_t> q_body = {KLINK_KIND_REQ, 0x10, 0, CMD_KEEPALIVE};
  auto q_raw = encode_tx_after_sync(MOCK_CONNECT_ADDR, MOCK_M9_ADDR, q_body.data(), q_body.size(), 0x0043);
  auto r_raw = query_m9(m9, q_body);
  radio.inject_rx_raw(MockSx1262Radio::make_bitshifted_pair(q_raw, r_raw, 3), -61);

  hub.loop();
  assert(ts_discovery.has_state());
  assert(ts_discovery.state.find("M9=0xAABBCC") != std::string::npos);
  assert(ts_discovery.state.find("Connect=0x112233") != std::string::npos);
  assert(hub.state().session_valid);
  assert(hub.state().pairing[0] == MOCK_M9_ADDR);
  assert(hub.state().pairing[1] == MOCK_DISPLAY_ADDR);
  assert(hub.state().pairing[2] == MOCK_CONNECT_ADDR);

  // Even at SAV level, discovery_mode MUST block every TX attempt!
  assert(!hub.send_set_out(0, 0, 1));
  assert(!hub.send_write_param_f32(10, 7.1f));
  hub.loop();
  assert(radio.tx_count == 0);
  std::printf("[PASS] test_discovery_mode_zero_tx\n");
}

// ============================================================================
// Scenario 2: Passive Coexistence RX -> Full Home Assistant Entity Publishing
// ============================================================================
static void test_passive_rx_publishes_all_entities() {
  set_mock_millis(5000);
  VirtualKlereoM9 m9;
  MockSx1262Radio radio(m9);
  KlereoLocalHub hub;

  sensor::Sensor s_water, s_air, s_ph, s_redox, s_ph_tank, s_cl_tank, s_watts, s_rpm, s_rssi;
  binary_sensor::BinarySensor bs_cover, bs_filt, bs_shock, bs_link;
  text_sensor::TextSensor ts_speed;
  text_sensor::TextSensor ts_alert;
  KlereoOutputSwitch sw_light(&hub, 0);
  KlereoFiltrationModeSelect sel_filt(&hub);
  KlereoNumber num_ph(&hub, KlereoNumberKind::PH_SETPOINT);
  KlereoNumber num_redox(&hub, KlereoNumberKind::REDOX_SETPOINT);
  KlereoNumber num_vf1(&hub, KlereoNumberKind::VF1_PERCENT);
  KlereoNumber num_vf2(&hub, KlereoNumberKind::VF2_PERCENT);

  hub.set_radio_override(&radio);
  hub.set_m9_address(MOCK_M9_ADDR);
  hub.set_connect_address(MOCK_CONNECT_ADDR);
  hub.set_access_level(AccessLevel::CLIENT);
  hub.set_water_temp_sensor(&s_water);
  hub.set_air_temp_sensor(&s_air);
  hub.set_ph_sensor(&s_ph);
  hub.set_redox_sensor(&s_redox);
  hub.set_ph_tank_sensor(&s_ph_tank);
  hub.set_chlorine_tank_sensor(&s_cl_tank);
  hub.set_pump_watts_sensor(&s_watts);
  hub.set_pump_rpm_sensor(&s_rpm);
  hub.set_rssi_sensor(&s_rssi);
  hub.set_cover_open_binary_sensor(&bs_cover);
  hub.set_filtration_running_binary_sensor(&bs_filt);
  hub.set_filtration_speed_text_sensor(&ts_speed);
  hub.set_shock_active_binary_sensor(&bs_shock);
  hub.set_link_ok_binary_sensor(&bs_link);
  hub.set_last_alert_text_sensor(&ts_alert);
  hub.set_lighting_switch(&sw_light);
  hub.set_filtration_mode_select(&sel_filt);
  hub.set_ph_setpoint_number(&num_ph);
  hub.set_redox_setpoint_number(&num_redox);
  hub.set_vf1_percent_number(&num_vf1);
  hub.set_vf2_percent_number(&num_vf2);
  hub.setup();

  // 1) Probes (0x89 for indices 1, 6, 7, 8, 16, 17, 18)
  for (uint8_t idx : {uint8_t(1), uint8_t(6), uint8_t(7), uint8_t(8), uint8_t(16), uint8_t(17), uint8_t(18)}) {
    radio.inject_rx_raw(query_m9(m9, build_read_probe_val(idx, idx)), -58);
    hub.loop();
  }
  assert(std::fabs(s_water.state - 27.5f) < 0.01f);
  assert(std::fabs(s_air.state - 22.0f) < 0.01f);
  assert(std::fabs(s_ph.state - 7.25f) < 0.01f);
  assert(std::fabs(s_redox.state - 710.0f) < 0.5f);
  assert(std::fabs(s_ph_tank.state - 80.0f) < 0.5f);
  assert(std::fabs(s_cl_tank.state - 65.0f) < 0.5f);
  assert(bs_cover.state == false);  // Contact at 100 = closed = OFF
  assert(std::fabs(s_rssi.state - (-58.0f)) < 0.1f);
  assert(bs_link.state == true);

  // 2) Params (0x91) & ExtraParams (0xB0: VF config + PMP telemetry 0x0500)
  radio.inject_rx_raw(query_m9(m9, build_read_params(1, 0, 32)), -59);
  hub.loop();
  radio.inject_rx_raw(query_m9(m9, build_read_extra_params(2, 0, 20)), -59);
  hub.loop();
  radio.inject_rx_raw(query_m9(m9, build_read_extra_params(3, 0x0500, 20)), -59);
  hub.loop();
  assert(std::fabs(num_ph.state - 7.3f) < 0.01f);
  assert(std::fabs(num_redox.state - 700.0f) < 0.5f);
  assert(std::fabs(num_vf1.state - 45.0f) < 0.1f);
  assert(std::fabs(num_vf2.state - 70.0f) < 0.1f);
  assert(std::fabs(s_watts.state - 420.0f) < 0.5f);
  assert(std::fabs(s_rpm.state - 2100.0f) < 0.5f);
  write_u16_le(m9.pmp + 10, 0x8000);  // PmpError: no data link with the pump
  write_u16_le(m9.pmp + 4, 0xFFFF);   // -1 W
  radio.inject_rx_raw(query_m9(m9, build_read_extra_params(9, 0x0500, 20)), -59);
  hub.loop();
  assert(std::isnan(s_watts.state) && std::isnan(s_rpm.state));
  write_u16_le(m9.pmp + 10, 0);
  write_u16_le(m9.pmp + 4, 420);
  radio.inject_rx_raw(query_m9(m9, build_read_extra_params(10, 0x0500, 20)), -59);
  hub.loop();
  assert(std::fabs(s_watts.state - 420.0f) < 0.5f);

  // 3) Out status (0x96): out 0 = Lighting ON, out 1 = Filtration Manual Speed 2
  m9.out_mode[0] = 0x10;  // manual ON
  m9.out_flags[0] = 0x0001;
  m9.out_mode[1] = 0x20;  // manual (m=0), speed 2 (st=2)
  m9.out_flags[1] = 0x0001;
  m9.out_map_byte[1] = (2u << 5) | 1u;  // Relay 1, running at speed 2
  radio.inject_rx_raw(query_m9(m9, build_read_out(4, 0)), -60);
  hub.loop();
  radio.inject_rx_raw(query_m9(m9, build_read_out(5, 1)), -60);
  hub.loop();
  assert(sw_light.state == true);
  assert(bs_filt.state == true);
  assert(sel_filt.state == "Vitesse 2");
  assert(ts_speed.state == "Vitesse 2");
  assert(bs_shock.state == false);

  std::printf("[PASS] test_passive_rx_publishes_all_entities\n");
}

// ============================================================================
// Scenario 3: RBAC Enforcement & EEPROM Deduplication
// ============================================================================
static void test_rbac_and_eeprom_dedup() {
  set_mock_millis(10000);
  VirtualKlereoM9 m9;
  MockSx1262Radio radio(m9);
  KlereoLocalHub hub;

  hub.set_radio_override(&radio);
  hub.set_m9_address(MOCK_M9_ADDR);
  hub.set_connect_address(MOCK_CONNECT_ADDR);
  hub.set_access_level(AccessLevel::CLIENT);
  hub.setup();

  // Pre-load M9 params into hub state (ConsignePH @10 = 7.3)
  radio.inject_rx_raw(query_m9(m9, build_read_params(1, 0, 32)), -60);
  hub.loop();

  // At CLIENT (10): lighting (out 0) ALLOWED; ConsignePH (@10, needs ADVANCED 16) DENIED; chemical pump (out 2, needs SAV 30) DENIED
  assert(hub.send_set_out(0, 0, 1));
  run_for(hub, 500);
  assert(radio.tx_count == 1);
  assert((m9.out_flags[0] & 1u) == 1u);
  assert(m9.out_mode[0] == 0x10);

  assert(!hub.send_write_param_f32(10, 7.2f));
  assert(!hub.send_set_out(2, 0, 1));  // pH dosing pump blocked!
  hub.loop();
  assert(radio.tx_count == 1);

  hub.set_access_level(AccessLevel::ADVANCED);
  assert(hub.effective_access_level() == AccessLevel::ADVANCED);

  // Now ConsignePH (7.2) SUCCEEDS; chemical pump (out 2) & VF1 speed (extra @3, needs EXPERT 20) still DENIED
  assert(hub.send_write_param_f32(10, 7.2f));
  run_for(hub, 500);
  assert(radio.tx_count == 2);
  assert(std::fabs(read_f32_le(m9.params + 10) - 7.2f) < 0.001f);
  assert(!hub.send_set_out(2, 0, 1));
  assert(!hub.send_write_extra_u8(3, 50));

  // EEPROM write deduplication: sync hub state with 7.2, then request 7.2 again -> 0 TX!
  radio.inject_rx_raw(query_m9(m9, build_read_params(2, 0, 32)), -60);
  hub.loop();
  assert(hub.send_write_param_f32(10, 7.2f));  // returns true (dedup skipped TX)
  run_for(hub, 500);
  assert(radio.tx_count == 2);

  std::printf("[PASS] test_rbac_and_eeprom_dedup\n");
}

// ============================================================================
// Scenario 4: Packet Loss & 3x Retry + 180s Link Watchdog + Standalone Polling
// ============================================================================
static void test_retries_watchdog_and_standalone() {
  set_mock_millis(20000);
  VirtualKlereoM9 m9;
  MockSx1262Radio radio(m9);
  KlereoLocalHub hub;
  binary_sensor::BinarySensor bs_link;
  sensor::Sensor s_water;

  hub.set_radio_override(&radio);
  hub.set_m9_address(MOCK_M9_ADDR);
  hub.set_connect_address(MOCK_CONNECT_ADDR);
  hub.set_access_level(AccessLevel::CLIENT);
  hub.set_link_ok_binary_sensor(&bs_link);
  hub.set_water_temp_sensor(&s_water);
  hub.setup();

  // Drop first 2 TX packets -> hub must retry automatically and succeed on attempt #3
  m9.drop_next_tx_count = 2;
  assert(hub.send_set_out(5, 0, 1));  // AUX1 ON
  run_for(hub, 2000);
  assert(radio.tx_count == 3);
  assert((m9.out_flags[5] & 1u) == 1u);
  assert(bs_link.state == true);

  // 180 s link watchdog -> link_ok drops to false after 181 s without RX
  advance_mock_millis(181000);
  hub.loop();
  assert(bs_link.state == false);

  // Switch to experimental STANDALONE mode -> hub autonomously polls M9 (probes, outs, params, extra)
  hub.set_standalone_allowed(true);
  hub.set_mode(BridgeMode::STANDALONE);
  run_for(hub, 36000);
  assert(s_water.has_state());
  assert(std::fabs(s_water.state - 27.5f) < 0.01f);
  assert(bs_link.state == true);

  std::printf("[PASS] test_retries_watchdog_and_standalone\n");
}

// ============================================================================
// Scenario 5: Clean failure handling when SX1262 hardware is absent (mirrors QEMU)
// ============================================================================
static void test_missing_sx1262_fails_gracefully() {
  VirtualKlereoM9 m9;
  MockSx1262Radio radio(m9);
  radio.fail_begin = true;
  KlereoLocalHub hub;
  hub.set_radio_override(&radio);
  hub.setup();
  assert(hub.is_failed());
  hub.loop();  // Must be safe no-op without crash
  assert(radio.tx_count == 0);
  std::printf("[PASS] test_missing_sx1262_fails_gracefully\n");
}

// ============================================================================
// Scenario 6: Native ESPHome config (RBAC 2-step lock, apply discovery, USB/OTA & HA update entities)
// ============================================================================
static void test_native_config_rbac_lock_and_updates() {
  set_mock_millis(30000);
  VirtualKlereoM9 m9;
  MockSx1262Radio radio(m9);
  KlereoLocalHub hub;
  KlereoAccessLevelSelect sel_rbac(&hub);
  KlereoBridgeModeSelect sel_mode(&hub);
  KlereoDiscoveryModeSwitch sw_disc(&hub);
  KlereoOnlineFwCheckSwitch sw_fw_chk(&hub);
  text_sensor::TextSensor ts_latest_fw;
  text_sensor::TextSensor ts_cmd_status;
  KlereoOutputSwitch sw_light(&hub, 0);
  KlereoFirmwareUpdate upd_m9;
  KlereoFirmwareUpdate upd_disp;

  upd_m9.set_hub(&hub);
  upd_m9.set_target(KlereoFirmwareTarget::M9_MKPC);
  upd_disp.set_hub(&hub);
  upd_disp.set_target(KlereoFirmwareTarget::DISPLAY_MKAF);

  hub.set_radio_override(&radio);
  hub.set_discovery_mode(true);
  hub.set_access_level(AccessLevel::READONLY);
  hub.set_access_level_select(&sel_rbac);
  hub.set_bridge_mode_select(&sel_mode);
  hub.set_discovery_mode_switch(&sw_disc);
  hub.set_online_fw_check_switch(&sw_fw_chk);
  hub.set_lighting_switch(&sw_light);
  hub.set_klereo_latest_fw_text_sensor(&ts_latest_fw);
  hub.set_last_command_status_text_sensor(&ts_cmd_status);
  hub.set_m9_firmware_update(&upd_m9);
  hub.set_display_firmware_update(&upd_disp);
  hub.setup();
  upd_m9.setup();
  upd_disp.setup();

  assert(sel_rbac.state == "Readonly (0)");
  assert(sw_disc.state == true);
  assert(ts_cmd_status.state.find("Découverte") != std::string::npos);

  // Clicking Lighting ON in Readonly(0) must snap back immediately to OFF and publish refusal feedback!
  sw_light.turn_on();
  assert(sw_light.state == false);
  assert(sw_light.publish_count_ >= 1);
  assert(ts_cmd_status.state.find("Refusé") != std::string::npos);

  // Direct RBAC switching (0..40 persisted in NVS) with warning status on 18/20+
  assert(hub.set_runtime_access_level(AccessLevel::ADVANCED));
  assert(hub.effective_access_level() == AccessLevel::ADVANCED);
  assert(sel_rbac.state == "Avancé (16)");
  assert(ts_cmd_status.state.find("OK") != std::string::npos);

  assert(hub.set_runtime_access_level(AccessLevel::PISCINIER));
  assert(hub.effective_access_level() == AccessLevel::PISCINIER);
  assert(sel_rbac.state == "Piscinier (18)");
  assert(ts_cmd_status.state.find("Attention") != std::string::npos);

  assert(hub.set_runtime_access_level(AccessLevel::EXPERT));
  assert(hub.effective_access_level() == AccessLevel::EXPERT);
  assert(sel_rbac.state == "Expert (20)");
  assert(ts_cmd_status.state.find("Attention") != std::string::npos);

  // Discover M9 + Connect pair passively, then apply in 1 click
  auto q_probe = build_read_probe_val(0x20, 16);
  auto q_raw = encode_tx_after_sync(MOCK_CONNECT_ADDR, MOCK_M9_ADDR, q_probe.data(), q_probe.size(), 0x0043);
  Frame qf;
  assert(decode_raw_after_sync(q_raw.data(), q_raw.size(), qf));
  auto r_raw = m9.handle_request(qf);
  radio.inject_rx_raw(MockSx1262Radio::make_bitshifted_pair(q_raw, r_raw, 4), -61);
  hub.loop();

  assert(hub.apply_discovered_rf_ids());
  assert(hub.m9_address() == MOCK_M9_ADDR);
  assert(hub.connect_address() == MOCK_CONNECT_ADDR);
  assert(!hub.discovery_mode());
  assert(sw_disc.state == false);

  // Test Klereo software index HTML parser + native HA update entities
  const std::string sample_html =
      "<li>Carte mère M9: <a href=\"MKPC213A.klr\">MKPC213A.klr</a></li>"
      "<li>Carte afficheur M9: <a href=\"MKAF213A.klr\">MKAF213A.klr</a></li>"
      "<li>Ancien: <a href=\"MKPC210G.klr\">MKPC210G.klr</a></li>";
  auto idx = parse_klereo_software_index(sample_html);
  assert(idx.ok);
  assert(idx.m9_mkpc.found && idx.m9_mkpc.version == "2.13A" && idx.m9_mkpc.filename == "MKPC213A.klr");
  assert(idx.display_mkaf.found && idx.display_mkaf.version == "2.13A" && idx.display_mkaf.filename == "MKAF213A.klr");
  assert(compare_klereo_version("2.10G", "2.13A") < 0);
  assert(compare_klereo_version("213A", "2.13A") == 0);

  hub.apply_software_index(idx);
  assert(ts_latest_fw.state == "M9: 2.13A · Aff: 2.13A");
  assert(upd_m9.update_info.current_version.empty());
  assert(upd_m9.update_info.latest_version.empty());
  assert(upd_m9.published_count_ == 0);
  assert(upd_m9.state == update::UPDATE_STATE_UNKNOWN);  // installed unknown -> never published (no false HA alert!)

  // Once M9 reports 2.10G -> native HA update entity switches to AVAILABLE!
  hub.set_installed_versions("210G", "213A");
  assert(upd_m9.update_info.latest_version == "2.13A");
  assert(upd_m9.state == update::UPDATE_STATE_AVAILABLE);
  assert(upd_m9.update_info.current_version == "2.10G");
  assert(upd_disp.state == update::UPDATE_STATE_NO_UPDATE);

  // Test local web server toggle switch (delayed stop 250 ms + immediate restart)
  KlereoWebServerSwitch sw_web(&hub);
  hub.set_web_server_switch(&sw_web);
  assert(!hub.web_server_enabled() && !hub.web_server_applied());  // Unauthenticated: OFF by default
  sw_web.turn_on();
  sw_web.loop();
  assert(hub.web_server_enabled() && hub.web_server_applied());
  sw_web.turn_off();
  assert(!hub.web_server_enabled());
  assert(sw_web.state == false);
  // Still applied during the 250 ms HTTP flush grace period
  sw_web.loop();
  assert(hub.web_server_applied());
  esphome::advance_mock_millis(300);
  sw_web.loop();
  assert(!hub.web_server_applied());
  // Re-enabling starts listener on next loop tick immediately
  sw_web.turn_on();
  assert(hub.web_server_enabled());
  assert(sw_web.state == true);
  sw_web.loop();
  assert(hub.web_server_applied());

  // Test schedule & hex parsers for native HA api: actions
  std::vector<uint8_t> pl;
  assert(KlereoLocalHub::parse_schedule_spec(5, "00:00-00:30", pl));
  assert(pl.size() == 12 && pl[0] == 0x03 && pl[1] == 0x00 && pl[11] == 0x00);
  assert(KlereoLocalHub::parse_schedule_spec(5, "off", pl));
  assert(pl.size() == 12 && pl[0] == 0x00);
  assert(KlereoLocalHub::parse_schedule_spec(5, "03 00 00 00 00 00 00 00 00 00 00 00", pl));
  assert(pl.size() == 12 && pl[0] == 0x03);
  assert(KlereoLocalHub::parse_schedule_spec(0xFE, "00:00-00:30:2", pl));
  // Slot 0 = speed 2 (0b010 at bits 0..2), Slot 1 = speed 2 (0b010 at bits 3..5) -> 0b00_010_010 = 0x12
  assert(pl.size() == 36 && pl[0] == 0x12 && pl[1] == 0x00);
  assert(!KlereoLocalHub::parse_schedule_spec(5, "bad-input", pl));
  assert(!KlereoLocalHub::parse_schedule_spec(5, "0300", pl));  // wrong length

  std::vector<uint8_t> raw;
  assert(KlereoLocalHub::parse_hex_bytes("23 00", raw) && raw.size() == 2 && raw[0] == 0x23 && raw[1] == 0x00);
  assert(!KlereoLocalHub::parse_hex_bytes("ZZ", raw));
  assert(!KlereoLocalHub::parse_hex_bytes("123", raw));  // odd nibble count

  // Test send_set_plages_spec / send_write_extra_hex through hub TX queue
  assert(hub.send_set_plages_spec(5, "00:00-00:30"));
  assert(hub.send_write_extra_hex(0x0012, "24"));

  // Test USB/OTA K-Link builders & RESP_USB_STATUS parsing
  auto usb_q = build_usb_status(0x31, 0);
  assert(usb_q.size() == 5 && usb_q[3] == CMD_USB_STATUS && usb_q[4] == 0x00);
  auto usb_bkp = build_usb_backup(0x32);
  assert(usb_bkp.size() == 6 && usb_bkp[3] == CMD_USB_BACKUP_RESTORE && usb_bkp[4] == 0x01 && usb_bkp[5] == 0x00);
  auto usb_rst = build_usb_restore(0x33, 2);
  assert(usb_rst.size() == 6 && usb_rst[3] == CMD_USB_BACKUP_RESTORE && usb_rst[4] == 0x12);
  auto reb = build_delayed_reboot(0x34);
  assert(reb.size() == 4 && reb[3] == CMD_DELAYED_REBOOT);

  // Test Aux 1..4 modes (out 5, 6, 7, 9), Heater mode (out 4), pH mode (out 2), Disinfectant mode (out 3)
  // & RegulModes nibbles (params @130)
  KlereoAuxModeSelect sel_aux1(&hub, 5);
  KlereoAuxModeSelect sel_aux4(&hub, 9);
  KlereoHeaterModeSelect sel_heat(&hub);
  KlereoPhModeSelect sel_ph(&hub);
  KlereoDisinfectantModeSelect sel_disinf(&hub, 3);
  KlereoRegulModeSelect sel_pool(&hub, 0);
  hub.set_aux1_mode_select(&sel_aux1);
  hub.set_aux4_mode_select(&sel_aux4);
  hub.set_heater_mode_select(&sel_heat);
  hub.set_ph_mode_select(&sel_ph);
  hub.set_disinfectant_mode_select(&sel_disinf);
  hub.set_pool_mode_select(&sel_pool);

  // Hub is at EXPERT(20) & discovery OFF -> all these commands must enqueue & succeed on VirtualKlereoM9!
  sel_aux1.make_call_option("Minuterie");
  sel_aux4.make_call_option("Plages horaires");
  sel_heat.make_call_option("Chauffage");
  sel_ph.make_call_option("Régulé");
  sel_disinf.make_call_option("Synchro");  // Shock: see test_shock_treatment
  run_for(hub, 4000);
  assert((m9.out_mode[5] & 0x0Fu) == 2u);   // Aux1 Minuterie
  assert((m9.out_mode[9] & 0x0Fu) == 1u);   // Aux4 Plages horaires
  assert((m9.out_mode[4] & 0x0Fu) == 3u);   // Heater Chauffage
  assert((m9.out_mode[2] & 0x0Fu) == 3u);   // pH Régulé
  assert((m9.out_mode[3] & 0x0Fu) == 4u);   // Disinfectant Synchro

  // Test USB & Klereo OTA guardrails (incompatible ESP vs not plugged into M9 vs confirmed M9 USB)
  assert(!hub.is_usb_supported());
  assert(!hub.is_usb_ready_for_m9());
  assert(!hub.send_usb_backup());
  assert(ts_cmd_status.state.find("ESP32-S3 requis") != std::string::npos);
  upd_m9.perform(false);
  assert(ts_cmd_status.state.find("ESP32-S3 requis") != std::string::npos);

  // ESP32-S3 supported, but on wall charger (not enumerated by M9 USB Host) -> still blocked!
  hub.usb_key().set_test_override(true, true, false);
  assert(!hub.is_usb_ready_for_m9());
  assert(!hub.send_usb_backup());
  assert(ts_cmd_status.state.find("non branché") != std::string::npos);
  upd_m9.perform(false);
  assert(ts_cmd_status.state.find("directement sur le port USB du M9") != std::string::npos);

  // ESP32-S3 enumerated by a USB Host, but M9 has not confirmed via 0x3A->0xA1 -> still blocked!
  hub.usb_key().set_test_override(true, true, true);
  assert(!hub.is_usb_ready_for_m9());
  assert(!hub.send_usb_backup());
  assert(ts_cmd_status.state.find("non confirmée par le M9") != std::string::npos);

  // Inject real M9 0xA1 USB status confirming key present -> now USB backup is allowed!
  std::vector<uint8_t> usb_resp = {KLINK_KIND_RESP, 0x41, 0x09, RESP_USB_STATUS, 0x00,
                                   0x01, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00};
  auto usb_resp_raw = encode_tx_after_sync(MOCK_M9_ADDR, MOCK_CONNECT_ADDR, usb_resp.data(), usb_resp.size(), 0x0000);
  radio.inject_rx_raw(usb_resp_raw, -60);
  hub.loop();
  assert(hub.is_usb_ready_for_m9());
  assert(hub.send_usb_backup());

  std::printf("[PASS] test_native_config_rbac_lock_and_updates\n");
}

static void test_m9_hardware_auto_filtering() {
  // 1) Fresh boot with filter_m9_entities=true and no M9 scanned yet -> ALL M9 entities hidden via set_internal(true)
  VirtualKlereoM9 m9;
  MockSx1262Radio radio(m9);
  KlereoLocalHub hub;
  sensor::Sensor s_water, s_ph, s_redox, s_chl, s_air2, s_pump_w, s_cell_v;
  binary_sensor::BinarySensor bs_floc;
  KlereoOutputSwitch sw_light(&hub, 0);
  KlereoOutputSwitch sw_aux1(&hub, 5);
  KlereoOutputSwitch sw_aux3(&hub, 7);
  KlereoSyncClockButton btn_sync(&hub);
  KlereoFilterM9Switch sw_filt(&hub);
  text_sensor::TextSensor ts_status;

  hub.set_radio_override(&radio);
  hub.set_discovery_mode(true);
  hub.set_water_temp_sensor(&s_water);
  hub.set_ph_sensor(&s_ph);
  hub.set_redox_sensor(&s_redox);
  hub.set_chlorine_sensor(&s_chl);
  hub.set_air2_temp_sensor(&s_air2);
  hub.set_pump_watts_sensor(&s_pump_w);
  hub.set_cell_voltage_sensor(&s_cell_v);
  hub.set_flocculant_running_binary_sensor(&bs_floc);
  hub.set_lighting_switch(&sw_light);
  hub.set_aux1_switch(&sw_aux1);
  hub.set_aux3_switch(&sw_aux3);
  hub.set_sync_clock_button(&btn_sync);
  hub.set_filter_m9_entities_switch(&sw_filt);
  hub.set_last_command_status_text_sensor(&ts_status);
  hub.setup();

  assert(sw_filt.state == true);
  assert(s_water.is_internal());
  assert(s_chl.is_internal());
  assert(sw_light.is_internal());
  assert(btn_sync.is_internal());
  // Refresh button refused before any M9 frame is observed
  assert(!hub.apply_detected_m9_hardware());

  // 2) Observe real M9 frames passively during discovery:
  //    Probes 16(water), 17(pH), 18(Redox) active; Probe 11(chlorine) = -1000 inactive
  for (uint8_t pidx : {uint8_t(16), uint8_t(17), uint8_t(18), uint8_t(11)}) {
    auto body = m9.make_probe_reply(0x10 + pidx, pidx);
    auto raw = encode_tx_after_sync(MOCK_M9_ADDR, MOCK_CONNECT_ADDR, body.data(), body.size(), 0x0000);
    radio.inject_rx_raw(raw, -60);
    hub.loop();
  }
  //    Outputs: out 0 (Light, map=1) & out 5 (Aux1, map=5) mapped; out 7 (Aux3, map=31) unmapped!
  auto inject_out_info = [&](uint8_t oidx, uint8_t map) {
    std::vector<uint8_t> b(26, 0);
    b[0] = KLINK_KIND_RESP; b[1] = 0x50 + oidx; b[2] = 22; b[3] = RESP_OUT;
    b[4] = oidx; b[5] = 0; b[6] = map;
    radio.inject_rx_raw(encode_tx_after_sync(MOCK_M9_ADDR, MOCK_CONNECT_ADDR, b.data(), b.size(), 0x0000), -60);
    hub.loop();
  };
  inject_out_info(0, 1);
  inject_out_info(5, 5);
  inject_out_info(7, 31);  // unmapped!

  //    ExtraParams @1 VFOutsCount=0x0C (4 speeds -> VF pump detected)
  std::vector<uint8_t> b_extra = {KLINK_KIND_RESP, 0x60, 4, RESP_EXTRA_PARAMS, 0x01, 0x00, 0x01, 0x0C};
  radio.inject_rx_raw(encode_tx_after_sync(MOCK_M9_ADDR, MOCK_CONNECT_ADDR, b_extra.data(), b_extra.size(), 0x0000), -60);
  hub.loop();

  // A partial profile would hide existing entities: refused until a full Connect cycle (~2 min) was observed
  assert(!hub.apply_detected_m9_hardware());
  assert(hub.last_command_status().find("observation") != std::string::npos);
  advance_mock_millis(131000);
  assert(hub.apply_detected_m9_hardware());
  M9HardwareProfile saved = hub.saved_m9_hardware_profile();
  assert(saved.valid);
  assert((saved.probes_mask & (1u << 16)) != 0);
  assert((saved.probes_mask & (1u << 11)) == 0);
  assert((saved.outs_mask & (1u << 0)) != 0);
  assert((saved.outs_mask & (1u << 5)) != 0);
  assert((saved.outs_mask & (1u << 7)) == 0);
  assert((saved.flags & HW_FLAG_VF_PUMP) != 0);
  assert((saved.flags & HW_FLAG_ELECTROLYZER) == 0);

  // 3) Simulated reboot with saved NVS profile in CLIENT(10):
  //    - Present hardware + <= Client(10) controls -> exposed!
  //    - Absent hardware OR > Client(10) controls (pH setpoint=16, VF1=20) -> hidden via set_internal(true)!
  KlereoLocalHub hub2;
  sensor::Sensor s2_water, s2_ph, s2_redox, s2_chl, s2_air2, s2_pump_w, s2_cell_v;
  binary_sensor::BinarySensor bs2_floc;
  KlereoOutputSwitch sw2_light(&hub2, 0);
  KlereoOutputSwitch sw2_aux1(&hub2, 5);
  KlereoOutputSwitch sw2_aux3(&hub2, 7);
  KlereoNumber num2_ph_sp(&hub2, KlereoNumberKind::PH_SETPOINT);
  KlereoNumber num2_vf1(&hub2, KlereoNumberKind::VF1_PERCENT);
  KlereoSyncClockButton btn2_sync(&hub2);
  text_sensor::TextSensor ts2_aux3_plan;
  event::Event ev2_alert;
  text_sensor::TextSensor ts2_alert;

  hub2.set_radio_override(&radio);
  hub2.set_access_level(AccessLevel::CLIENT);
  hub2.set_m9_address(MOCK_M9_ADDR);
  hub2.set_saved_m9_hardware_profile(saved);
  hub2.set_water_temp_sensor(&s2_water);
  hub2.set_ph_sensor(&s2_ph);
  hub2.set_redox_sensor(&s2_redox);
  hub2.set_chlorine_sensor(&s2_chl);
  hub2.set_air2_temp_sensor(&s2_air2);
  hub2.set_pump_watts_sensor(&s2_pump_w);
  hub2.set_cell_voltage_sensor(&s2_cell_v);
  hub2.set_flocculant_running_binary_sensor(&bs2_floc);
  hub2.set_lighting_switch(&sw2_light);
  hub2.set_aux1_switch(&sw2_aux1);
  hub2.set_aux3_switch(&sw2_aux3);
  hub2.set_ph_setpoint_number(&num2_ph_sp);
  hub2.set_vf1_percent_number(&num2_vf1);
  hub2.set_sync_clock_button(&btn2_sync);
  hub2.set_schedule_text_sensor(4, &ts2_aux3_plan);
  hub2.set_last_alert_text_sensor(&ts2_alert);
  hub2.set_alert_event(&ev2_alert);
  hub2.setup();

  // Present on this pool + allowed in CLIENT(10) -> exposed
  assert(!s2_water.is_internal());
  assert(!s2_ph.is_internal());
  assert(!s2_redox.is_internal());
  assert(!s2_pump_w.is_internal());
  assert(!sw2_light.is_internal());
  assert(!sw2_aux1.is_internal());
  assert(!btn2_sync.is_internal());
  assert(!ev2_alert.is_internal());
  // Absent on this pool -> hidden!
  assert(s2_chl.is_internal());
  assert(s2_air2.is_internal());
  assert(s2_cell_v.is_internal());
  assert(bs2_floc.is_internal());
  assert(sw2_aux3.is_internal());
  // Present hardware, but ABOVE CLIENT(10) RBAC -> hidden via set_internal(true)!
  assert(num2_ph_sp.is_internal());  // requires ADVANCED (16)
  assert(num2_vf1.is_internal());    // requires EXPERT (20)
  assert(ts2_aux3_plan.is_internal());  // Schedule of an absent output

  // Electrolyser: output 3 has no relay (map 31) but its mode, including Traitement Choc, stays available
  {
    for (int elec = 0; elec < 2; ++elec) {
      M9HardwareProfile p = saved;
      p.outs_mask &= static_cast<uint16_t>(~(1u << 3));
      if (elec) p.flags |= HW_FLAG_ELECTROLYZER;
      KlereoLocalHub h;
      KlereoDisinfectantModeSelect sel_mode(&h, 3);
      binary_sensor::BinarySensor bs_shock, bs_running;
      h.set_radio_override(&radio);
      h.set_access_level(AccessLevel::PISCINIER);
      h.set_m9_address(MOCK_M9_ADDR);
      h.set_saved_m9_hardware_profile(p);
      h.set_disinfectant_mode_select(&sel_mode);
      h.set_shock_active_binary_sensor(&bs_shock);
      h.set_disinfectant_running_binary_sensor(&bs_running);
      h.setup();
      assert(sel_mode.is_internal() == !elec);
      assert(bs_shock.is_internal() == !elec);
      assert(bs_running.is_internal());  // No dosing pump on output 3
    }
  }

  // 4) Test native ESPHome `event` entity on 0x9A alerts (typed + deduplicated)
  auto inject_alert = [&](uint8_t code, uint32_t ts) {
    std::vector<uint8_t> b(17, 0);
    b[0] = KLINK_KIND_RESP; b[1] = 0x70; b[2] = 13; b[3] = RESP_ALERT;
    b[4] = 0; b[5] = code;
    b[13] = static_cast<uint8_t>(ts & 0xFFu);
    b[14] = static_cast<uint8_t>((ts >> 8) & 0xFFu);
    b[15] = static_cast<uint8_t>((ts >> 16) & 0xFFu);
    b[16] = static_cast<uint8_t>((ts >> 24) & 0xFFu);
    radio.inject_rx_raw(encode_tx_after_sync(MOCK_M9_ADDR, MOCK_CONNECT_ADDR, b.data(), b.size(), 0x0000), -60);
    hub2.loop();
  };
  inject_alert(33, 1700000000u);  // First alert read after boot = history, not news
  assert(ev2_alert.trigger_count_ == 0);
  inject_alert(10, 1700000100u);
  assert(ev2_alert.trigger_count_ == 1);
  assert(ev2_alert.last_event == "defaut_sonde");
  assert(ts2_alert.state == "Sonde non reçue : coffret (code 10)");
  // Same alert polled again -> deduplicated (no duplicate HA event!)
  inject_alert(10, 1700000100u);
  assert(ev2_alert.trigger_count_ == 1);
  // New alert code 34 -> triggers suspension_regulation!
  inject_alert(34, 1700000200u);
  assert(ev2_alert.trigger_count_ == 2);
  assert(ev2_alert.last_event == "suspension_regulation");

  // 5) Test last_command_ok() for api.respond structured responses
  assert(!hub2.send_enable_probe(1, true));  // requires Piscinier (18), active is Client (10)
  assert(!hub2.last_command_ok());
  assert(hub2.last_command_status().find("Piscinier") != std::string::npos);

  // 6) Simulated reboot in READONLY(0) -> sensors visible, ALL controls hidden!
  KlereoLocalHub hub3;
  sensor::Sensor s3_water;
  KlereoOutputSwitch sw3_light(&hub3, 0);
  KlereoSyncClockButton btn3_sync(&hub3);
  hub3.set_radio_override(&radio);
  hub3.set_access_level(AccessLevel::READONLY);
  hub3.set_saved_m9_hardware_profile(saved);
  hub3.set_water_temp_sensor(&s3_water);
  hub3.set_lighting_switch(&sw3_light);
  hub3.set_sync_clock_button(&btn3_sync);
  hub3.setup();
  assert(!s3_water.is_internal());
  assert(sw3_light.is_internal());
  assert(btn3_sync.is_internal());

  std::printf("[PASS] test_m9_hardware_auto_filtering\n");
}

// ============================================================================
// Scenario 8: Code-review hardening (airtime timeout, VF relay safety, bounds, 0x0F discovery, USB filtering)
// ============================================================================
static void test_code_review_hardening() {
  set_mock_millis(50000);
  VirtualKlereoM9 m9;
  MockSx1262Radio radio(m9);
  KlereoLocalHub hub;
  text_sensor::TextSensor ts_status;

  hub.set_radio_override(&radio);
  hub.set_m9_address(MOCK_M9_ADDR);
  hub.set_connect_address(MOCK_CONNECT_ADDR);
  hub.set_access_level(AccessLevel::EXPERT);
  hub.set_last_command_status_text_sensor(&ts_status);
  hub.setup();

  // 1) SetOut (0xAE = 162 B raw = ~89 ms airtime) must scale rx_timeout_ms >= 130 ms
  assert(hub.send_set_out(0, 0, 1));
  run_for(hub, 500);
  assert(radio.last_rx_timeout_ms >= 130u);
  assert((m9.out_flags[0] & 1u) == 1u);

  // 2) Bounds guards on send_write_param_raw / send_set_out / send_enable_probe + last_command_ok() updates
  assert(!hub.send_write_param_raw(250, {1, 2, 3, 4, 5, 6, 7, 8}));  // 250+8 > 256 -> refused, no OOB!
  assert(!hub.last_command_ok());
  assert(!hub.send_set_out(16, 0, 1));
  assert(!hub.last_command_ok());
  assert(!hub.send_enable_probe(32, true));
  assert(!hub.last_command_ok());

  // 3) EEPROM dedup no-op must reset last_command_ok() to true even after a prior failure!
  radio.inject_rx_raw(query_m9(m9, build_read_params(1, 0, 32)), -60);
  hub.loop();
  assert(hub.send_write_param_f32(10, 7.3f));  // already 7.3 in m9.params -> dedup no-op
  assert(hub.last_command_ok());

  // 4) VF speed % safety: MUST reject on wired relay pump (pump_type == 0) and unmanaged (pump_type == 7)!
  m9.extra[1] = 0x02;  // pump_type=0 (PUMP_WIRED relay), 2 outputs
  m9.extra[7] = 0x00;  // VF0IsOnOff=0
  radio.inject_rx_raw(query_m9(m9, build_read_extra_params(2, 0, 16)), -60);
  hub.loop();
  assert((hub.detected_m9_hardware_profile().flags & HW_FLAG_VF_PUMP) == 0);
  assert((hub.detected_m9_hardware_profile().flags & HW_FLAG_KLEREOFLO) == 0);
  assert(!hub.send_set_vf_speed_percent(1, 50));  // BLOCKED: would corrupt relay index!
  assert(!hub.last_command_ok());
  assert(hub.last_command_status().find("KlereoFlô") != std::string::npos);

  m9.extra[1] = 0x38;  // pump_type=7 (Unmanaged)
  radio.inject_rx_raw(query_m9(m9, build_read_extra_params(3, 0, 16)), -60);
  hub.loop();
  assert((hub.detected_m9_hardware_profile().flags & HW_FLAG_VF_PUMP) == 0);

  // Switch to Bus KlereoFlô (pump_type=1) WITHOUT contactor (VF0IsOnOff=0 -> VF1 at offset 2):
  // MUST succeed in Expert (20) without being falsely blocked as SAV (30)!
  m9.extra[1] = 0x0C;  // pump_type=1 (KlereoFlô), 4 speeds
  m9.extra[2] = 40;
  m9.extra[10] = 0x00;  // VFSpeed1 bit 31 = 0 (no contactor)
  radio.inject_rx_raw(query_m9(m9, build_read_extra_params(4, 0, 16)), -60);
  hub.loop();
  assert((hub.detected_m9_hardware_profile().flags & HW_FLAG_VF_PUMP) != 0);
  assert((hub.detected_m9_hardware_profile().flags & HW_FLAG_KLEREOFLO) != 0);
  assert(hub.send_set_vf_speed_percent(1, 55));
  assert(hub.last_command_ok());
  run_for(hub, 500);
  assert(m9.extra[2] == 55);

  // 5) Discovery RF must NOT confuse 0x0F (M9 -> Display) with Connect, and prefers 0xAD pairing table!
  KlereoLocalHub hub_disc;
  hub_disc.set_radio_override(&radio);
  hub_disc.set_discovery_mode(true);
  hub_disc.setup();
  assert(!hub_disc.apply_discovered_rf_ids());  // empty -> refused with clear status
  assert(!hub_disc.last_command_ok());

  std::vector<uint8_t> bcast_0f(100, 0);
  bcast_0f[0] = KLINK_KIND_RESP;
  bcast_0f[1] = 0x10;
  bcast_0f[2] = 96;
  bcast_0f[3] = RESP_BROADCAST_OUTS;
  for (int i = 0; i < 5; ++i) {
    radio.inject_rx_raw(encode_tx_after_sync(MOCK_M9_ADDR, 0xDDEEFF, bcast_0f.data(), bcast_0f.size(), 0x0000), -60);
    hub_disc.loop();
  }
  // Inject authoritative 0xAD session frame (M9=0xAABBCC, Display=0xDDEEFF, Connect=0x112233)
  std::vector<uint8_t> q_ka = {KLINK_KIND_REQ, 0x20, 0x00, CMD_KEEPALIVE};
  radio.inject_rx_raw(query_m9(m9, q_ka), -58);
  hub_disc.loop();
  assert(hub_disc.apply_discovered_rf_ids());
  assert(hub_disc.m9_address() == MOCK_M9_ADDR);
  assert(hub_disc.connect_address() == MOCK_CONNECT_ADDR);  // MUST be Connect, NOT Display 0xDDEEFF!

  // 6) USB virtual key switch & backup button filtering (hidden if unsupported; visible by RBAC when supported)
  KlereoLocalHub hub_usb;
  KlereoUsbKeySwitch sw_usb(&hub_usb);
  KlereoUsbBackupButton btn_bkp(&hub_usb);
  hub_usb.set_radio_override(&radio);
  hub_usb.set_access_level(AccessLevel::CLIENT);
  hub_usb.usb_key().set_test_override(true, false, false);
  hub_usb.set_usb_key_switch(&sw_usb);
  hub_usb.set_usb_backup_button(&btn_bkp);
  hub_usb.setup();
  assert(!sw_usb.is_internal());  // Client(10) + ESP32-S3 -> visible
  assert(btn_bkp.is_internal());  // Requires Avancé(16) -> hidden

  // 7) Expanded standalone poll covers params @130 (RegulModes) and alerts (0x26 -> 0x9A)
  KlereoLocalHub hub_sa;
  hub_sa.set_radio_override(&radio);
  hub_sa.set_m9_address(MOCK_M9_ADDR);
  hub_sa.set_connect_address(MOCK_CONNECT_ADDR);
  hub_sa.set_access_level(AccessLevel::CLIENT);
  hub_sa.set_standalone_allowed(true);
  hub_sa.set_mode(BridgeMode::STANDALONE);
  M9HardwareProfile small_hw;
  small_hw.valid = true;
  small_hw.probes_mask = (1u << 16);
  small_hw.outs_mask = (1u << 0);
  small_hw.flags = HW_FLAG_HAS_M9;
  hub_sa.set_saved_m9_hardware_profile(small_hw);
  hub_sa.setup();
  // 1 probe + 1 out + 8 params + 5 extra + 4 alerts = 19 steps; the 16 alerts take 4 cycles
  run_for(hub_sa, 5 * 19 * 4000);
  assert(hub_sa.state().has_param_range(130, 2));
  for (const auto &a : hub_sa.state().alerts) assert(a.valid);

  std::printf("[PASS] test_code_review_hardening\n");
}

// ============================================================================
// Standalone mode is locked by default: neither YAML/NVS (set_mode) nor the HA select can enable it
// ============================================================================
static void test_standalone_mode_locked() {
  set_mock_millis(1000);
  VirtualKlereoM9 m9;
  MockSx1262Radio radio(m9);
  KlereoLocalHub hub;
  KlereoBridgeModeSelect sel_mode(&hub);
  hub.set_radio_override(&radio);
  hub.set_m9_address(MOCK_M9_ADDR);
  hub.set_connect_address(MOCK_CONNECT_ADDR);
  hub.set_access_level(AccessLevel::CLIENT);
  hub.set_bridge_mode_select(&sel_mode);
  hub.set_mode(BridgeMode::STANDALONE);
  assert(hub.mode() == BridgeMode::COEXISTENCE);
  hub.setup();

  sel_mode.make_call_option("Autonome (expérimental)");
  assert(hub.mode() == BridgeMode::COEXISTENCE);
  assert(!hub.last_command_ok());
  assert(sel_mode.state == "Coexistence (Connect)");
  run_for(hub, 30000);
  assert(radio.tx_count == 0);  // No autonomous polling
  sel_mode.make_call_option("Coexistence (Connect)");
  assert(hub.mode() == BridgeMode::COEXISTENCE);
  std::printf("[PASS] test_standalone_mode_locked\n");
}

// ============================================================================
// Regression tests: command safety
// ============================================================================
struct Rig {
  explicit Rig(AccessLevel lvl, uint32_t t0 = 100000) : radio(m9) {
    set_mock_millis(t0);
    hub.set_radio_override(&radio);
    hub.set_m9_address(MOCK_M9_ADDR);
    hub.set_connect_address(MOCK_CONNECT_ADDR);
    hub.set_access_level(lvl);
  }
  void read_all() {
    for (int off = 0; off < 256; off += 32) hear(build_read_params(1, static_cast<uint8_t>(off), 32));
    hear(build_read_extra_params(2, 0, 32));
    hear(build_read_extra_params(3, 176, 16));
  }
  void hear(const std::vector<uint8_t> &q) {
    radio.inject_rx_raw(query_m9(m9, q), -60);
    hub.loop();
  }
  bool status_has(const char *txt) const { return hub.last_command_status().find(txt) != std::string::npos; }
  VirtualKlereoM9 m9;
  MockSx1262Radio radio;
  KlereoLocalHub hub;
};

static void test_write_cache_is_coherent() {
  Rig r(AccessLevel::EXPERT);
  KlereoNumber num_ph(&r.hub, KlereoNumberKind::PH_SETPOINT);
  r.hub.set_ph_setpoint_number(&num_ph);
  r.hub.setup();
  r.read_all();

  // 7.3 -> 7.5 -> back to 7.3: the last write must not be skipped as "identical"
  num_ph.make_call_value(7.5f);
  assert(std::fabs(num_ph.state - 7.3f) < 0.001f);  // Not applied yet: the entity must not pretend it is
  run_for(r.hub, 500);
  assert(std::fabs(num_ph.state - 7.5f) < 0.001f);
  assert(r.status_has("OK : confirmé"));
  num_ph.make_call_value(7.3f);
  run_for(r.hub, 500);
  assert(std::fabs(read_f32_le(r.m9.params + 10) - 7.3f) < 0.001f);

  // Same thing while the first write is still queued
  assert(r.hub.send_write_param_f32(10, 7.6f));
  assert(r.hub.send_write_param_f32(10, 7.3f));
  run_for(r.hub, 1500);
  assert(std::fabs(read_f32_le(r.m9.params + 10) - 7.3f) < 0.001f);

  // Successive changes of a shared register: none may be lost
  assert(r.hub.send_set_regul_mode_nibble(1, 2));
  assert(r.hub.send_set_regul_mode_nibble(2, 1));
  run_for(r.hub, 1500);
  assert(r.m9.params[130] == 0x20 && r.m9.params[131] == 0x01);
  assert(r.hub.send_set_vf_function_speed(1, 2));
  assert(r.hub.send_set_vf_function_speed(2, 3));
  run_for(r.hub, 1500);
  assert(((r.m9.extra[7] | (r.m9.extra[8] << 8)) & 0x1F8) == ((2 << 3) | (3 << 6)));
  assert(r.m9.extra[10] == 0x80);  // Contactor bit preserved

  // Write sent by the Connect and overheard on the air: our cache must follow
  auto q = build_write_param_f32(0x55, 10, 7.1f);
  auto raw = encode_tx_after_sync(MOCK_CONNECT_ADDR, MOCK_M9_ADDR, q.data(), q.size(), 0x0043);
  Frame f;
  assert(decode_raw_after_sync(raw.data(), raw.size(), f));
  r.m9.handle_request(f);
  r.radio.inject_rx_raw(raw);
  r.hub.loop();
  assert(std::fabs(num_ph.state - 7.1f) < 0.001f);
  const int tx = r.radio.tx_count;
  assert(r.hub.send_write_param_f32(10, 7.3f));
  run_for(r.hub, 500);
  assert(r.radio.tx_count == tx + 1);
  assert(std::fabs(read_f32_le(r.m9.params + 10) - 7.3f) < 0.001f);

  // Auto-off timer
  r.hear(build_read_out(4, 0));
  assert(r.hub.send_set_auto_off(0, 30));
  run_for(r.hub, 500);
  const int tx2 = r.radio.tx_count;
  assert(r.hub.send_set_auto_off(0, 30));
  run_for(r.hub, 500);
  assert(r.radio.tx_count == tx2);
  assert(r.hub.send_set_auto_off(0, 60));
  assert(r.hub.send_set_auto_off(0, 30));
  run_for(r.hub, 1500);
  assert(r.radio.tx_count == tx2 + 2);
  std::printf("[PASS] test_write_cache_is_coherent\n");
}

static void test_shock_treatment() {
  Rig r(AccessLevel::PISCINIER);
  KlereoDisinfectantModeSelect sel(&r.hub, 3);
  KlereoNumber ph_hold(&r.hub, KlereoNumberKind::PH_HOLD_HOURS), hold(&r.hub, KlereoNumberKind::TRAIT_HOLD_HOURS);
  r.hub.set_disinfectant_mode_select(&sel);
  r.hub.set_ph_hold_number(&ph_hold);
  r.hub.set_trait_hold_number(&hold);
  r.m9.out_mode[3] = 0x13;
  r.m9.out_flags[3] = 0x1C48;  // Other settings of the output, plus a stale "running" flag
  r.hub.setup();
  assert(!r.hub.send_set_out(3, 5, 0));  // Flags unknown: never guess them
  r.read_all();
  r.hear(build_read_out(4, 3));

  sel.make_call_option("Traitement Choc");
  run_for(r.hub, 1500);
  assert(r.m9.shocks_started == 1);
  assert(r.m9.out_mode[3] == 0x15 && r.m9.shock_recur == 0x1234);
  assert(r.m9.out_flags[3] == 0x1C48);  // Other flags untouched, start flag consumed
  assert(sel.state == "Traitement Choc");

  assert(!r.hub.send_set_out(3, 5, 2));  // Already running: would restart the 24 h
  assert(!r.hub.send_set_out(15, 5, 2));
  run_for(r.hub, 1500);
  assert(r.m9.shocks_started == 1);

  ph_hold.make_call_value(24.0f);
  run_for(r.hub, 1500);
  assert(r.m9.last_hold[4] == 24 && r.m9.last_hold[2] == 2 && r.m9.last_hold[5] == 2);  // pH only
  assert(ph_hold.state == 24.0f && !(hold.state == 24.0f));

  sel.make_call_option("Régulé");
  run_for(r.hub, 1500);
  assert((r.m9.out_mode[3] & 0x0Fu) == 3u && sel.state == "Régulé");
  sel.make_call_option("Traitement Choc");  // A new one is possible once the first is over
  run_for(r.hub, 1500);
  assert(r.m9.shocks_started == 2);
  std::printf("[PASS] test_shock_treatment\n");
}

// WiFi LoRa 32 V4 near a real M9: noise at -77 dBm with isolated peaks, frames at -60 dBm and above.
static void test_output_is_read_again_after_a_command() {
  Rig r(AccessLevel::CLIENT);
  KlereoOutputSwitch sw(&r.hub, 0);
  r.hub.set_lighting_switch(&sw);
  r.hub.setup();
  r.hear(build_read_out(1, 0));
  sw.turn_on();
  run_for(r.hub, 500);
  assert(sw.state);
  const auto ack_on = r.m9.make_set_out_ack(9);
  sw.turn_off();
  run_for(r.hub, 500);
  assert(!sw.state);
  // Late broadcast with the previous state
  r.radio.inject_rx_raw(encode_tx_after_sync(MOCK_M9_ADDR, MOCK_CONNECT_ADDR, ack_on.data(), ack_on.size(), 0), -60);
  r.hub.loop();
  assert(sw.state);
  run_for(r.hub, 4000);
  assert(!sw.state);
  std::printf("[PASS] test_output_is_read_again_after_a_command\n");
}

static void test_noisy_channel_still_transmits() {
  Rig r(AccessLevel::CLIENT);
  r.radio.noise_rssi = -77;
  r.radio.noise_peak_every = 7;
  r.hub.setup();
  run_for(r.hub, 20000);
  assert(r.hub.send_set_out(0, 0, 1));
  run_for(r.hub, 1500);
  assert(r.m9.out_mode[0] == 0x10);
  r.radio.channel_busy = true;  // A real frame still blocks
  assert(r.hub.send_set_out(0, 0, 0));
  run_for(r.hub, 1500);
  assert(r.m9.out_mode[0] == 0x10);
  r.radio.channel_busy = false;
  run_for(r.hub, 1500);
  assert(r.m9.out_mode[0] == 0x00);
  std::printf("[PASS] test_noisy_channel_still_transmits\n");
}

static void test_timer_mode_switch() {
  Rig r(AccessLevel::CLIENT);
  KlereoOutputSwitch sw(&r.hub, 0);
  KlereoAuxModeSelect sel(&r.hub, 0);
  r.hub.set_lighting_switch(&sw);
  r.hub.set_lighting_mode_select(&sel);
  r.hub.setup();
  r.read_all();
  r.hear(build_read_out(4, 0));
  auto is = [&](uint8_t mode, bool on) {
    run_for(r.hub, 1500);
    return r.m9.out_mode[0] == mode && (r.m9.out_flags[0] & 1u) == (on ? 1u : 0u) && sw.state == on;
  };
  sw.turn_on();
  assert(is(0x10, true));  // Manual stays manual
  sw.turn_off();
  assert(is(0x00, false));
  sel.make_call_option("Minuterie");
  assert(is(0x12, true));  // Starts the countdown
  sw.turn_off();
  assert(is(0x02, false));  // Off, still in timer mode
  sw.turn_on();
  assert(is(0x12, true));
  sel.make_call_option("Arrêt");
  assert(is(0x00, false));
  sel.make_call_option("Minuterie");
  sw.turn_on();  // At once, before the M9 has answered
  assert(is(0x12, true));
  sel.make_call_option("Arrêt");
  assert(is(0x00, false));
  sw.turn_on();
  assert(is(0x10, true));
  std::printf("[PASS] test_timer_mode_switch\n");
}

static void test_schedules() {
  std::vector<uint8_t> pl;
  auto round_trip = [&pl](int plan, const char *in, const char *out) {
    return KlereoLocalHub::parse_schedule_spec(plan, in, pl) &&
           KlereoLocalHub::format_schedule(pl.data(), plan == 0xFE) == out;
  };
  assert(round_trip(0, "19:00-22:15", "19:00-22:15"));
  assert(pl == std::vector<uint8_t>({0, 0, 0, 0, 0, 0, 0, 0, 0, 0xF0, 0xFF, 0x01}));  // Same bytes as a real M9
  assert(round_trip(0, " 08:00-12:00 , 14:00-18:15", "08:00-12:00,14:00-18:15"));
  assert(round_trip(0, "22:00-01:30", "00:00-01:30,22:00-24:00"));
  assert(round_trip(0, "00:00-24:00", "00:00-24:00") && round_trip(0, "Aucune", "Aucune") && round_trip(0, "", "Aucune"));
  assert(round_trip(0xFE, "10:00-12:00:1,12:00-13:00:3", "10:00-12:00:1,12:00-13:00:3"));
  assert(round_trip(0xFE, "10:00-18:15", "10:00-18:15:1"));
  for (const char *bad : {"08:00-12:00:2", "08:00-12:00 v2", "08:00-08:00", "24:00-25:00", "08:00"})
    assert(!KlereoLocalHub::parse_schedule_spec(0, bad, pl));
  for (const char *bad : {"08:00-12:00:5", "08:00-12:00:x", "08:00-12:00:2x"})
    assert(!KlereoLocalHub::parse_schedule_spec(0xFE, bad, pl));
  // 48 ranges do not fit in a Home Assistant state: raw bytes, which are accepted back
  std::vector<uint8_t> comb(36, 0);
  for (size_t s = 0; s < 96; s += 2) comb[s * 3 / 8] |= static_cast<uint8_t>(1u << (s * 3 % 8));
  const std::string hex = KlereoLocalHub::format_schedule(comb.data(), true);
  assert(hex.size() == 72 && KlereoLocalHub::parse_schedule_spec(0xFE, hex, pl) && pl == comb);

  Rig r(AccessLevel::CLIENT);
  text_sensor::TextSensor light, filt, aux4, regul, no_filt, no_heat, skim;
  r.hub.set_schedule_text_sensor(0, &light);
  r.hub.set_schedule_text_sensor(1, &filt);
  r.hub.set_schedule_text_sensor(5, &aux4);
  r.hub.set_schedule_text_sensor(6, &no_filt);
  r.hub.set_schedule_text_sensor(7, &no_heat);
  r.hub.set_schedule_text_sensor(8, &skim);
  r.hub.set_regulated_schedule_text_sensor(&regul);
  r.hub.set_filter_m9_entities(false);
  r.hub.setup();
  auto plan = [&r](uint8_t idx, std::vector<uint8_t> slots) {
    std::vector<uint8_t> b = {KLINK_KIND_RESP, 1, static_cast<uint8_t>(slots.size() + 1), RESP_PLAN, idx};
    b.insert(b.end(), slots.begin(), slots.end());
    r.radio.inject_rx_raw(encode_tx_after_sync(MOCK_M9_ADDR, MOCK_CONNECT_ADDR, b.data(), b.size(), 0x0000), -60);
    r.hub.loop();
  };
  assert(!r.hub.send_output_schedule(1, "10:00-18:15:1"));
  assert(r.status_has("configuration de la pompe"));  // Which of the two schedules is in use is not known yet

  // Pump of a real installation: Klereo bus, contactor, 4 speeds, regulation at speed 1
  const uint8_t vf[10] = {0x0D, 0x01, 45, 70, 100, 100, 0x88, 0x24, 0x0D, 0xC1};
  std::memcpy(r.m9.extra + 1, vf, sizeof(vf));
  r.hear(build_read_extra_params(2, 0, 16));
  plan(0, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0xF0, 0xFF, 0x01});
  plan(255, {0, 0, 0, 0, 0, 0, 0xFF, 0x07, 0, 0, 0, 0});
  assert(light.state == "19:00-22:15" && regul.state == "12:00-14:45 (V1, 45 %)");
  assert(KlereoLocalHub::parse_schedule_spec(0xFE, "10:00-18:15:1", pl));
  plan(0xFE, pl);
  assert(filt.state == "10:00-18:15:1");

  auto last_plan_write = [&r]() {
    for (auto it = r.m9.rx_requests.rbegin(); it != r.m9.rx_requests.rend(); ++it)
      if (it->cmd == CMD_SET_PLAGES) return static_cast<int>(it->body[4]);
    return -1;
  };
  assert(r.hub.send_output_schedule(1, "10:00-12:00:1,12:00-13:00:2"));
  run_for(r.hub, 1000);
  assert(last_plan_write() == 0xFE && filt.state == "10:00-12:00:1,12:00-13:00:2");
  run_for(r.hub, 1000);
  assert(std::any_of(r.m9.rx_requests.begin(), r.m9.rx_requests.end(),
                     [](const Frame &q) { return q.cmd == CMD_READ_PLAN && q.body[4] == 1; }));  // Read back
  assert(r.hub.send_output_schedule(0, "20:00-23:00"));
  run_for(r.hub, 2000);
  assert(last_plan_write() == 0 && light.state == "20:00-23:00");
  assert(!r.hub.send_output_schedule(0, "n'importe quoi"));
  assert(light.state == "20:00-23:00" && r.status_has("Refus"));
  assert(!r.hub.send_output_schedule(9, "08:00-09:00"));
  assert(r.hub.send_output_schedule(5, "08:00-09:00"));
  run_for(r.hub, 2000);
  assert(last_plan_write() == 8 && aux4.state == "08:00-09:00");  // Aux 4 = output 9 but schedule 8
  plan(18, {0, 0, 0, 0, 0, 0, 0x03, 0, 0, 0, 0, 0});
  plan(17, std::vector<uint8_t>(12, 0));
  plan(16, std::vector<uint8_t>(12, 0));
  assert(skim.state == "12:00-12:30" && no_filt.state == "Aucune");
  assert(r.hub.send_output_schedule(6, "14:00-15:00"));
  run_for(r.hub, 2000);
  assert(last_plan_write() == 17 && no_filt.state == "14:00-15:00" && no_heat.state == "Aucune");
  assert(r.hub.send_output_schedule(7, "22:00-06:00"));
  run_for(r.hub, 2000);
  assert(last_plan_write() == 16 && no_heat.state == "00:00-06:00,22:00-24:00");
  assert(r.hub.send_output_schedule(8, "Aucune"));
  run_for(r.hub, 2000);
  assert(last_plan_write() == 18 && skim.state == "Aucune" && no_filt.state == "14:00-15:00");
  assert(!r.hub.send_set_plages_spec(4, "08:00-09:00") && r.status_has("Piscinier"));  // Flocculant
  r.m9.extra[1] = 0x0B;  // 2 speeds + contactor
  r.hear(build_read_extra_params(2, 0, 16));
  assert(!r.hub.send_output_schedule(1, "10:00-12:00:3"));
  assert(r.status_has("vitesse absente"));

  // Readonly: the schedules stay visible, writing them is refused
  Rig ro(AccessLevel::READONLY);
  text_sensor::TextSensor ro_light;
  ro.hub.set_schedule_text_sensor(0, &ro_light);
  ro.hub.set_filter_m9_entities(false);
  ro.hub.setup();
  assert(!ro_light.is_internal());
  assert(!ro.hub.send_output_schedule(0, "08:00-09:00") && ro.status_has("Refus"));
  std::printf("[PASS] test_schedules\n");
}

static void test_backwash_starts_pump() {
  Rig r(AccessLevel::CLIENT);
  KlereoFiltrationModeSelect sel(&r.hub);
  r.hub.set_filtration_mode_select(&sel);
  r.hub.setup();
  r.read_all();
  sel.make_call_option("Contre-lavage");
  run_for(r.hub, 1500);
  assert(r.m9.out_mode[1] == 0x12 && (r.m9.out_flags[1] & 1u) == 1u);
  std::printf("[PASS] test_backwash_starts_pump\n");
}

static void test_failed_command_is_reported() {
  Rig r(AccessLevel::ADVANCED);
  KlereoOutputSwitch sw(&r.hub, 0);
  r.hub.set_lighting_switch(&sw);
  r.hub.setup();
  r.read_all();
  r.hear(build_read_out(4, 0));
  r.m9.drop_next_tx_count = 3;
  sw.turn_on();
  assert(r.hub.last_command_queued() && r.status_has("En cours"));
  assert(!sw.state);
  run_for(r.hub, 3000);
  assert(r.radio.tx_count == 3);
  assert(!sw.state);
  assert(!r.hub.last_command_ok() && r.status_has("Échec"));

  // ACK lost three times: the M9 may have applied the value, so "back to the old one" must be sent
  r.m9.drop_next_tx_count = 3;
  assert(r.hub.send_write_param_f32(10, 7.5f));
  run_for(r.hub, 3000);
  const int tx = r.radio.tx_count;
  assert(r.hub.send_write_param_f32(10, 7.3f));
  run_for(r.hub, 500);
  assert(r.radio.tx_count == tx + 1);

  // A reply to somebody else's request must not validate our command
  r.radio.corrupt_reply_cnt = true;
  assert(r.hub.send_set_out(0, 0, 1));
  run_for(r.hub, 3000);
  assert(r.status_has("Échec"));

  // Without RF IDs, refuse immediately instead of silently dropping
  r.hub.set_connect_address(0);
  assert(!r.hub.send_set_out(0, 0, 1) && r.status_has("IDs RF"));
  std::printf("[PASS] test_failed_command_is_reported\n");
}

static void test_safety_bounds_on_every_path() {
  Rig r(AccessLevel::ADVANCED);
  KlereoNumber num_ph(&r.hub, KlereoNumberKind::PH_SETPOINT);
  r.hub.set_ph_setpoint_number(&num_ph);
  r.hub.setup();
  // Partial write of a float before the first read: the resulting value is unknown
  assert(!r.hub.send_write_param_hex(12, "40 40"));
  r.read_all();
  assert(!r.hub.send_write_param_f32(10, 3.0f));
  assert(!r.hub.send_write_param_hex(10, "00 00 40 40"));        // 3.0 through the raw action
  assert(!r.hub.send_write_param_hex(12, "40 40"));              // 3.x through a partial write
  assert(!r.hub.send_write_param_hex(6, "0000803F 00004040"));   // Hidden inside a longer write
  assert(!r.hub.send_write_param_f32(10, NAN));
  assert(!r.hub.send_write_param_hex(10, "0000C07F"));           // NaN
  num_ph.make_call_value(NAN);
  assert(!r.hub.last_command_ok());
  assert(!r.hub.send_write_param_f32(6, 50.0f));                 // Chlorine setpoint had no bounds at all
  assert(!r.hub.send_write_param_f32(266, 7.2f));                // Must not be truncated to 10
  assert(!r.hub.send_write_param_hex(-1, "00"));
  assert(!r.hub.send_write_extra_hex(65536 + 18, "20"));
  assert(!r.hub.send_write_extra_u8(18, 200));

  // RBAC: only 4 bits of the mode are transmitted, 21 & 0x0F = 5 (shock)
  assert(!r.hub.send_set_out(0, 21, 2));
  assert(!r.hub.send_set_out(0, 22, 2));
  assert(!r.hub.send_set_out(256, 0, 1));
  assert(!r.hub.send_set_out(0, 0, 17));

  // Schedules: dosing plans need Piscinier (18), unknown plans and wrong lengths are refused
  assert(!r.hub.send_set_plages_spec(3, "00:00-24:00") && r.status_has("Piscinier"));
  assert(!r.hub.send_set_plages(200, std::vector<uint8_t>(12, 0)));
  assert(!r.hub.send_set_plages(0xFE, std::vector<uint8_t>(12, 0)));
  assert(!r.hub.send_set_plages(259, std::vector<uint8_t>(12, 0)));
  assert(r.hub.send_set_plages_spec(5, "08:00-12:00"));
  run_for(r.hub, 1000);
  assert(r.radio.tx_count == 2 && r.m9.rx_requests.back().cmd == CMD_READ_PLAN);  // The write and its read-back

  r.hub.set_access_level(AccessLevel::EXPERT);
  r.m9.extra[1] = 0x02;  // Wired pump: bytes 3..6 are relay numbers
  r.hear(build_read_extra_params(2, 0, 32));
  assert(!r.hub.send_write_extra_hex(3, "32"));
  assert(!r.hub.send_write_param_u16(130, 0x0700));  // Unknown pH corrector type
  r.hub.set_access_level(AccessLevel::PISCINIER);
  assert(r.hub.send_set_plages_spec(3, "08:00-12:00"));
  r.hub.set_access_level(AccessLevel::BE);
  assert(!r.hub.send_write_param_f32(10, NAN));
  assert(!r.hub.send_calibrate_probe(17, NAN));
  assert(!r.hub.send_set_probe_thresholds(17, 8.0f, 7.0f));
  std::printf("[PASS] test_safety_bounds_on_every_path\n");
}

static void test_max_filter_time_in_quarter_hours() {
  Rig r(AccessLevel::CLIENT);
  KlereoNumber num(&r.hub, KlereoNumberKind::MAX_FILTER_TIME);
  r.hub.set_max_filter_time_number(&num);
  r.hub.setup();
  r.m9.params[5] = 96;
  r.read_all();
  assert(num.state == 24.0f);
  num.make_call_value(10.0f);
  run_for(r.hub, 500);
  assert(r.m9.params[5] == 40 && num.state == 10.0f);
  num.make_call_value(8.0f);
  run_for(r.hub, 500);
  assert(r.m9.params[5] == 32 && num.state == 8.0f);
  num.make_call_value(7.75f);  // Below the minimum of the display
  run_for(r.hub, 500);
  assert(r.m9.params[5] == 32 && num.state == 8.0f && r.status_has("Refusé"));
  assert(!r.hub.send_set_auto_off(0, 1) && !r.hub.send_set_auto_off(0, 241));
  assert(r.hub.send_set_auto_off(0, 2) && r.hub.send_set_auto_off(0, 240));
  run_for(r.hub, 1500);

  // Night heating control: quarter hours too, 255 = disabled
  KlereoNumber heat(&r.hub, KlereoNumberKind::HEAT_CONTROL_TIME);
  r.hub.set_heat_control_time_number(&heat);
  r.hub.set_access_level(AccessLevel::ADVANCED);
  r.m9.params[4] = 255;
  r.hear(build_read_params(1, 0, 32));
  assert(heat.state == 0.0f);
  heat.make_call_value(2.5f);
  run_for(r.hub, 500);
  assert(r.m9.params[4] == 10 && heat.state == 2.5f);
  heat.make_call_value(0.0f);
  run_for(r.hub, 500);
  assert(r.m9.params[4] == 255 && heat.state == 0.0f);

  // Cover contact: closed above 50 like in the M9 firmware
  binary_sensor::BinarySensor cover;
  r.hub.set_cover_open_binary_sensor(&cover);
  for (float pct : {10.0f, 50.0f, 51.0f, 100.0f}) {
    r.m9.probe_vals[8] = pct;
    r.hear(build_read_probe_val(1, 8));
    assert(cover.state == (pct <= 50.0f));  // ON = open
  }
  std::printf("[PASS] test_max_filter_time_in_quarter_hours\n");
}

// ============================================================================
// Regression tests: transmitter
// ============================================================================
static void test_tx_queue_order_and_expiry() {
  Rig r(AccessLevel::CLIENT);
  r.hub.setup();
  auto commands = [&r] {  // Without the automatic reads (module versions, output after a command)
    return std::count_if(r.m9.rx_requests.begin(), r.m9.rx_requests.end(), [](const Frame &f) { return f.cmd == CMD_SET_OUT; });
  };
  assert(r.hub.send_set_out(5, 0, 1));
  assert(r.hub.send_set_out(6, 0, 1));
  assert(r.hub.send_set_out(7, 0, 1));
  run_for(r.hub, 2500);
  assert(r.m9.rx_requests.size() == 3);
  for (int i = 0; i < 3; ++i) assert(r.m9.rx_requests[i].body[4] == 5 + i);  // FIFO

  // Busy channel: the command fails visibly, and is never sent later
  r.radio.channel_busy = true;
  assert(r.hub.send_set_out(0, 0, 1));
  run_for(r.hub, 16000);
  assert(r.status_has("Échec") && r.status_has("canal"));
  r.radio.channel_busy = false;
  run_for(r.hub, 5000);
  assert(commands() == 3);

  // Noisy room (-88 dBm): the threshold adapts instead of blocking forever
  r.radio.noise_rssi = -88;
  run_for(r.hub, 20000);
  assert(r.hub.noise_floor_dbm() == -88.0f);
  assert(r.hub.send_set_out(0, 0, 1));
  run_for(r.hub, 500);
  assert(commands() == 4);
  r.radio.noise_rssi = -110;

  // Listen-only period: pending commands are cancelled, not postponed
  r.radio.channel_busy = true;
  assert(r.hub.send_set_out(5, 0, 0));
  run_for(r.hub, 100);
  r.hub.set_runtime_discovery_mode(true);
  assert(r.status_has("annulée"));
  r.radio.channel_busy = false;
  run_for(r.hub, 5000);
  r.hub.set_runtime_discovery_mode(false);
  run_for(r.hub, 5000);
  assert(commands() == 4);

  // Bounded queue
  r.radio.channel_busy = true;
  int accepted = 0;
  for (int i = 0; i < 30; ++i) accepted += r.hub.send_set_out(5, 0, i & 1);
  assert(accepted == 16 && r.status_has("file de commandes pleine"));
  std::printf("[PASS] test_tx_queue_order_and_expiry\n");
}

static void test_duty_cycle_limit() {
  DutyCycleLimiter d;
  uint32_t now = 0xFFFFFF00u;  // Across the millis() wrap
  assert(d.allows(now, 36000, false) && !d.allows(now, 36001, false) && !d.allows(now, 27001, true));
  d.add(now, 30000);
  assert(d.allows(now, 6000, false) && !d.allows(now, 6001, false) && !d.allows(now, 1, true));
  assert(d.used_ms(now + 3600000u) == 30000);  // Still inside the last hour
  assert(d.used_ms(now + 3661000u) == 0);
  assert(klink_airtime_ms(38) == 24);

  // Standalone polling over 2 h stays below 1 % of any hour, and leaves room for user commands
  Rig r(AccessLevel::CLIENT);
  r.hub.set_standalone_allowed(true);
  r.hub.set_mode(BridgeMode::STANDALONE);
  r.hub.setup();
  for (int hour = 0; hour < 2; ++hour) {
    const uint32_t before = r.radio.tx_airtime_total_ms;
    run_for(r.hub, 3600000, 10);
    const uint32_t used = r.radio.tx_airtime_total_ms - before;
    assert(used > 18000 && used <= 27000);
  }
  assert(r.hub.send_set_out(0, 0, 1));
  run_for(r.hub, 1000);
  assert(r.m9.out_mode[0] == 0x10);

  // An automation gone wild is stopped at 36 s per hour
  int limited = 0;
  for (int i = 0; i < 3000; ++i) {
    r.hub.send_set_out(0, 0, i & 1);
    run_for(r.hub, 1000, 10);
    assert(r.hub.tx_airtime_last_hour_ms() <= 36000);
    limited += r.status_has("1 %");
  }
  assert(limited > 100);
  std::printf("[PASS] test_duty_cycle_limit\n");
}

static void test_passive_frame_not_lost_and_radio_recovery() {
  Rig r(AccessLevel::CLIENT);
  sensor::Sensor s_ph;
  r.hub.set_ph_sensor(&s_ph);
  r.hub.setup();
  assert(r.hub.send_set_out(0, 0, 1));
  r.hear(build_read_probe_val(1, 17));
  assert(std::fabs(s_ph.state - 7.25f) < 0.01f);
  run_for(r.hub, 1000);
  assert(r.m9.out_mode[0] == 0x10);

  r.radio.healthy = false;
  r.radio.fail_begin = true;
  run_for(r.hub, 10000);
  assert(r.status_has("radio SX1262") && r.radio.begin_count == 2);
  r.radio.fail_begin = false;
  run_for(r.hub, 31000);
  assert(r.radio.healthy && r.radio.begin_count == 3);
  assert(r.hub.send_set_out(0, 0, 0));
  run_for(r.hub, 1000);
  assert(r.m9.out_mode[0] == 0x00);
  std::printf("[PASS] test_passive_frame_not_lost_and_radio_recovery\n");
}

// ============================================================================
// Regression tests: measurements, discovery, USB
// ============================================================================
// Real burst of the Connect, sync words at 0 / 22 / 70 / 92 ms: configuration then value of each probe, every 1.15 s.
static void test_probe_burst_is_not_truncated() {
  for (uint32_t loop_ms : {1u, 5u, 11u, 16u}) {
    Rig r(AccessLevel::READONLY);
    sensor::Sensor s_ph, s_redox, s_rssi;
    r.hub.set_ph_sensor(&s_ph);
    r.hub.set_redox_sensor(&s_redox);
    r.hub.set_rssi_sensor(&s_rssi);
    r.radio.noise_rssi = -57;  // Level while the M9 replies, the Connect being at -63
    r.hub.setup();
    auto q_raw = [](const std::vector<uint8_t> &q) {
      return encode_tx_after_sync(MOCK_CONNECT_ADDR, MOCK_M9_ADDR, q.data(), q.size(), 0x0043);
    };
    uint32_t t = 100;
    for (uint8_t idx : {17, 18}) {
      const std::vector<uint8_t> cfg = {KLINK_KIND_REQ, idx, 1, 0x06, idx}, val = build_read_probe_val(static_cast<uint8_t>(idx + 1), idx);
      std::vector<uint8_t> cfg_reply(21, 0);
      cfg_reply[0] = KLINK_KIND_RESP; cfg_reply[1] = idx; cfg_reply[2] = 17; cfg_reply[3] = RESP_PROBE_CFG; cfg_reply[4] = idx;
      r.radio.air_frame(t, q_raw(cfg));
      r.radio.air_frame(t + 23, encode_tx_after_sync(MOCK_M9_ADDR, MOCK_CONNECT_ADDR, cfg_reply.data(), cfg_reply.size(), 0));
      r.radio.air_frame(t + 70, q_raw(val));
      r.radio.air_frame(t + 93, query_m9(r.m9, val));
      t += 1150;
    }
    run_for(r.hub, t + 300, loop_ms);
    assert(std::fabs(s_ph.state - 7.25f) < 0.01f);
    assert(s_redox.state == 710.0f);
    assert(s_rssi.state == -57.0f);
  }
  std::printf("[PASS] test_probe_burst_is_not_truncated\n");
}

static void test_stale_measurements_become_unknown() {
  Rig r(AccessLevel::CLIENT);
  sensor::Sensor s_ph, s_redox;
  binary_sensor::BinarySensor bs_link, bs_cover;
  r.hub.set_ph_sensor(&s_ph);
  r.hub.set_redox_sensor(&s_redox);
  r.hub.set_link_ok_binary_sensor(&bs_link);
  r.hub.set_cover_open_binary_sensor(&bs_cover);
  r.hub.setup();
  assert(bs_link.has_state() && !bs_link.state);  // Known from boot
  r.hear(build_read_probe_val(1, 17));
  r.hear(build_read_probe_val(1, 18));
  r.hear(build_read_probe_val(1, 8));
  const int published = s_redox.publish_count_;
  r.hear(build_read_probe_val(1, 18));
  assert(s_redox.publish_count_ == published);  // Unchanged value: not republished
  r.m9.probe_vals[17] = -1000.0f;
  r.hear(build_read_probe_val(1, 17));
  assert(std::isnan(s_ph.state) && !std::isnan(s_redox.state));
  assert(bs_link.state && bs_cover.has_state());
  run_for(r.hub, 181000, 50);
  assert(!bs_link.state && std::isnan(s_redox.state) && !bs_cover.has_state());
  r.hear(build_read_probe_val(1, 18));
  assert(s_redox.state == 710.0f);
  std::printf("[PASS] test_stale_measurements_become_unknown\n");
}

static void test_dead_radio_does_not_freeze_measurements() {
  Rig r(AccessLevel::CLIENT);
  sensor::Sensor s_ph;
  binary_sensor::BinarySensor bs_link;
  r.hub.set_ph_sensor(&s_ph);
  r.hub.set_link_ok_binary_sensor(&bs_link);
  r.hub.setup();
  r.hear(build_read_probe_val(1, 17));
  run_for(r.hub, 1000);
  assert(bs_link.state && !std::isnan(s_ph.state));
  r.radio.healthy = false;
  r.radio.fail_begin = true;
  run_for(r.hub, 181000, 50);
  assert(!bs_link.state && std::isnan(s_ph.state));
  std::printf("[PASS] test_dead_radio_does_not_freeze_measurements\n");
}

// Offsets and widths read in MKPC213A: these counters were all zero in the radio captures.
static void test_daily_counters_and_pump_layout() {
  Rig r(AccessLevel::READONLY);
  sensor::Sensor filt, heat, heat_tot, ph, dis, dis_tot, grams, flow, pct;
  r.hub.set_filtration_today_sensor(&filt);
  r.hub.set_heating_today_sensor(&heat);
  r.hub.set_heating_total_sensor(&heat_tot);
  r.hub.set_ph_today_ml_sensor(&ph);
  r.hub.set_disinfectant_today_ml_sensor(&dis);
  r.hub.set_disinfectant_total_liters_sensor(&dis_tot);
  r.hub.set_salt_grams_today_sensor(&grams);
  r.hub.set_pump_flow_sensor(&flow);
  r.hub.set_pump_speed_pct_sensor(&pct);
  r.hub.set_filter_m9_entities(false);
  r.hub.setup();
  uint8_t *p = r.m9.params;
  p[71] = p[85] = 18;
  write_u32_le(p + 90, 7200);
  write_u32_le(p + 98, 36000);
  write_u32_le(p + 188, 72000);  // 20 h: does not fit in 16 bits
  write_u16_le(p + 192, 600);
  write_u16_le(p + 194, 11);     // *_TOn: must not leak into the daily counters
  write_u16_le(p + 196, 1200);
  write_u16_le(p + 198, 22);
  write_u16_le(p + 202, 5400);
  write_u16_le(p + 204, 33);
  write_u32_le(p + 234, 12500);
  for (uint8_t off = 64; off >= 64; off = static_cast<uint8_t>(off + 32)) r.hear(build_read_params(1, off, 32));
  assert(filt.state == 20.0f && heat.state == 1.5f && heat_tot.state == 10.0f);
  assert(ph.state == 300.0f && dis.state == 600.0f && dis_tot.state == 3.6f && grams.state == 12.5f);

  KlinkState st;
  assert(!st.shock_active());
  write_u32_le(st.params + 206, 60000);
  std::memset(st.params_mask, 0xFF, sizeof(st.params_mask));
  assert(st.shock_active());

  auto hear_pump = [&r](uint8_t type) {
    std::vector<uint8_t> b(27, 0);
    b[0] = KLINK_KIND_RESP; b[2] = 23; b[3] = RESP_EXTRA_PARAMS; b[5] = 0x05; b[6] = 20;
    b[7 + 8] = 12;  // Flow
    b[7 + 9] = 3;   // Requested speed
    b[7 + 12] = 80;
    r.m9.extra[1] = static_cast<uint8_t>(type << 3);
    r.hear(build_read_extra_params(2, 0, 24));
    r.radio.inject_rx_raw(encode_tx_after_sync(MOCK_M9_ADDR, MOCK_CONNECT_ADDR, b.data(), b.size(), 0x0000), -60);
    r.hub.loop();
  };
  hear_pump(1);
  assert(flow.state == 12.0f && pct.state == 80.0f);
  hear_pump(2);
  assert(flow.state == 12.0f && std::isnan(pct.state));
  std::printf("[PASS] test_daily_counters_and_pump_layout\n");
}

static void test_discovery_ignores_neighbours() {
  Rig r(AccessLevel::READONLY);
  text_sensor::TextSensor ts;
  r.hub.set_m9_address(0);
  r.hub.set_connect_address(0);
  r.hub.set_discovery_mode(true);
  r.hub.set_discovery_text_sensor(&ts);
  r.hub.setup();
  assert(ts.state.find("En attente") != std::string::npos);

  const uint32_t OTHER_M9 = 0x4C4D4E, OTHER_CONNECT = 0x515253;
  std::vector<uint8_t> ad(34, 0);
  ad[0] = KLINK_KIND_RESP;
  ad[2] = 30;
  ad[3] = RESP_SESSION;
  const uint32_t table[3] = {OTHER_M9, 0x616263, OTHER_CONNECT};
  for (int i = 0; i < 3; ++i) {
    ad[12 + 3 * i] = static_cast<uint8_t>(table[i] >> 16);
    ad[13 + 3 * i] = static_cast<uint8_t>(table[i] >> 8);
    ad[14 + 3 * i] = static_cast<uint8_t>(table[i]);
  }
  auto other = [&](int8_t rssi) {
    r.radio.inject_rx_raw(encode_tx_after_sync(OTHER_M9, OTHER_CONNECT, ad.data(), ad.size(), 0x0000), rssi);
    r.hub.loop();
  };
  auto ours = [&](int8_t rssi) {
    r.radio.inject_rx_raw(query_m9(r.m9, build_read_probe_val(1, 17)), rssi);
    r.hub.loop();
  };
  ours(-50);
  for (int i = 0; i < 30; ++i) other(-54);
  advance_mock_millis(6000);
  other(-54);
  assert(ts.state.find("M9=0xAABBCC") < ts.state.find("M9=0x4C4D4E"));
  assert(!r.hub.apply_discovered_rf_ids() && r.status_has("plusieurs M9"));  // Too close to guess
  for (int i = 0; i < 30; ++i) other(-90);
  assert(r.hub.apply_discovered_rf_ids());
  assert(r.hub.m9_address() == MOCK_M9_ADDR && r.hub.connect_address() == MOCK_CONNECT_ADDR);

  // IDs applied too early for a complete hardware profile: it is saved automatically after a full cycle
  assert(!r.hub.saved_m9_hardware_profile().valid && r.status_has("~2 min"));
  for (int i = 0; i < 26; ++i) {
    r.hear(build_read_probe_val(1, 17));
    r.hear(build_read_out(1, 5));
    r.hear(build_read_extra_params(1, 0, 24));
    run_for(r.hub, 5000, 50);
  }
  run_for(r.hub, 1000);
  assert(r.hub.saved_m9_hardware_profile().valid);
  assert(r.hub.saved_m9_hardware_profile().outs_mask == (1u << 5));
  std::printf("[PASS] test_discovery_ignores_neighbours\n");
}

static void test_usb_key_is_confirmed_by_polling() {
  Rig r(AccessLevel::ADVANCED);
  binary_sensor::BinarySensor bs_usb;
  r.hub.set_usb_connected_m9_binary_sensor(&bs_usb);
  r.hub.usb_key().set_test_override(true, true, true);
  r.hub.setup();
  run_for(r.hub, 5000);
  assert(!r.hub.is_usb_ready_for_m9());
  r.m9.usb_key_seen = 1;
  run_for(r.hub, 12000);
  assert(r.hub.is_usb_ready_for_m9() && bs_usb.state);
  assert(r.hub.send_usb_backup());
  r.hub.unmount_usb_key();
  run_for(r.hub, 100);
  assert(!r.hub.is_usb_ready_for_m9() && !bs_usb.state);
  std::printf("[PASS] test_usb_key_is_confirmed_by_polling\n");
}

static void test_installed_versions_from_session_frame() {
  assert(KlinkState::version_from_session_id(0x3741D577u) == "213A");
  assert(KlinkState::version_from_session_id(0).empty());
  assert(KlinkState::version_from_session_id(0xFFFFFFFFu).empty());
  Rig r(AccessLevel::READONLY);
  r.hub.setup();
  assert(r.hub.installed_m9_version().empty());
  r.hear({KLINK_KIND_REQ, 1, 0, CMD_KEEPALIVE});
  assert(r.hub.installed_m9_version() == "2.13A" && r.hub.installed_display_version() == "2.10B");
  r.hub.set_installed_versions("", "");
  assert(r.hub.installed_m9_version() == "2.13A");
  std::printf("[PASS] test_installed_versions_from_session_frame\n");
}

// Home Assistant shows an update entity without versions as "up to date": it must be hidden until they are known.
static void test_update_entities_hidden_until_version_known() {
  struct Updates {
    explicit Updates(KlereoLocalHub &hub) {
      m9.set_target(KlereoFirmwareTarget::M9_MKPC);
      display.set_target(KlereoFirmwareTarget::DISPLAY_MKAF);
      m9.set_hub(&hub);
      display.set_hub(&hub);
      hub.set_m9_firmware_update(&m9);
      hub.set_display_firmware_update(&display);
    }
    KlereoFirmwareUpdate m9, display;
  };

  // Unknown versions: hidden, even with the M9 entity filter off
  Rig r(AccessLevel::READONLY);
  Updates u(r.hub);
  r.hub.set_filter_m9_entities(false);
  r.hub.setup();
  u.m9.setup();
  assert(u.m9.is_internal() && u.display.is_internal());
  assert(u.m9.published_count_ == 0);

  // Versions restored from flash: visible at once, without claiming anything about the online version
  Rig r2(AccessLevel::READONLY);
  Updates u2(r2.hub);
  r2.hub.set_installed_versions("210G", "");
  r2.hub.setup();
  u2.m9.setup();
  assert(!u2.m9.is_internal() && u2.display.is_internal());
  assert(u2.m9.published_count_ > 0 && u2.m9.update_info.current_version == "2.10G");
  assert(u2.m9.state == update::UPDATE_STATE_NO_UPDATE && u2.m9.update_info.latest_version == "2.10G");
  assert(u2.m9.update_info.summary.find("non vérifiée") != std::string::npos);
  KlereoSoftwareIndex idx = parse_klereo_software_index("<a href=\"MKPC213A.klr\">");
  r2.hub.apply_software_index(idx);
  assert(u2.m9.state == update::UPDATE_STATE_AVAILABLE && u2.m9.update_info.latest_version == "2.13A");

  // Versions heard during discovery are kept when the M9 is adopted, and replaced when it is another one
  Rig r3(AccessLevel::READONLY);
  r3.hub.set_m9_address(0x445566);
  r3.hub.set_installed_versions("201A", "201A");
  r3.hub.set_discovery_mode(true);
  r3.hub.setup();
  r3.hear({KLINK_KIND_REQ, 1, 0, CMD_KEEPALIVE});
  assert(r3.hub.installed_m9_version() == "2.01A");
  assert(r3.hub.apply_discovered_rf_ids());
  assert(r3.hub.installed_m9_version() == "2.13A" && r3.hub.installed_display_version() == "2.10B");
  std::printf("[PASS] test_update_entities_hidden_until_version_known\n");
}

static void test_module_versions() {
  // Both versions are read shortly after the first M9 frame, then once a day
  Rig r(AccessLevel::CLIENT);
  text_sensor::TextSensor ts_elec, ts_board;
  r.hub.set_filter_m9_entities(false);
  r.hub.set_electrolyser_version_text_sensor(&ts_elec);
  r.hub.set_sensor_board_version_text_sensor(&ts_board);
  r.m9.module_boards = {{117, 124}, {128, 128}};
  r.hub.setup();
  auto run_linked = [](Rig &rig, uint32_t seconds) {
    for (uint32_t s = 0; s < seconds; s += 100) {
      rig.hear(build_read_out(1, 0));  // The Connect keeps polling: the radio link stays up
      run_for(rig.hub, 100000, 20);
    }
  };
  run_for(r.hub, 60000);
  assert(r.m9.module_queries == 0);  // No radio link: nothing is sent
  run_linked(r, 100);
  assert(ts_elec.state == "2.13B (P124-A)" && ts_board.state == "2.13B (P128-A)");
  assert(r.m9.module_queries == 6);  // 117, 118, 128 twice each, and not 138
  run_linked(r, 7200);
  assert(r.m9.module_queries == 6);
  run_linked(r, 80000);
  assert(r.m9.module_queries == 12);

  // Never in Readonly or in discovery mode
  Rig ro(AccessLevel::READONLY);
  ro.hub.setup();
  run_linked(ro, 4000);
  assert(ro.m9.module_queries == 0 && ro.radio.tx_count == 0);

  // But an answer to the display is still used
  ro.m9.module_boards = {{117, 124}};
  ro.hear(build_read_module_version(1, 117));
  ro.hear(build_read_module_version(2, 117));
  assert(ro.hub.electrolyser_version() == "2.13B (P124-A)" && ro.radio.tx_count == 0);

  // Nothing fitted: no invented value
  Rig none(AccessLevel::CLIENT);
  none.hub.setup();
  run_linked(none, 200);
  assert(none.m9.module_queries == 8);
  assert(none.hub.electrolyser_version().empty() && none.hub.sensor_board_version().empty());

  // Unreadable record
  Frame f;
  f.valid = true;
  f.cmd = RESP_MODULE_VERSION;
  std::memset(f.body, 0xFF, sizeof(f.body));
  f.body[0] = KLINK_KIND_RESP;
  f.body_len = 32;
  ModuleVersion v;
  assert(!parse_module_version(f, v));
  std::printf("[PASS] test_module_versions\n");
}

static void test_alert_slots() {
  Rig r(AccessLevel::READONLY);
  text_sensor::TextSensor ts_last, ts_list;
  sensor::Sensor s_count;
  event::Event ev;
  r.hub.set_filter_m9_entities(false);
  r.hub.set_last_alert_text_sensor(&ts_last);
  r.hub.set_alert_list_text_sensor(&ts_list);
  r.hub.set_active_alerts_sensor(&s_count);
  r.hub.set_alert_event(&ev);
  r.hub.setup();
  auto read_slots = [&r](int n = 16) { for (int i = 0; i < n; ++i) r.hear(build_read_alert(1, static_cast<uint8_t>(i))); };

  // Nothing is claimed before the 16 slots have been read, and old alerts are not news
  r.m9.alerts[0] = {40, 7, 1000};
  read_slots(15);
  assert(!s_count.has_state() && ts_list.state.empty());
  read_slots();
  assert(s_count.state == 1.0f && ev.trigger_count_ == 0);
  assert(ts_last.state == "Électrolyseur : manque de sel (code 40)" && ts_list.state == ts_last.state);

  // A second alert lands in the next free slot: it must not be masked by the first one
  r.m9.alerts[1] = {7, 17, 2000};
  read_slots();
  read_slots();
  assert(s_count.state == 2.0f && ev.trigger_count_ == 1 && ev.last_event == "seuil_minimum");
  assert(ts_last.state == "Seuil minimum : pH (code 7)");
  assert(ts_list.state == "Électrolyseur : manque de sel (code 40) ; Seuil minimum : pH (code 7)");

  // The first one ends, a newer one reuses its slot
  r.m9.alerts[0] = {5, 1, 3000};
  read_slots();
  assert(ev.trigger_count_ == 2 && ev.last_event == "pile_faible" && ts_last.state == "Pile faible : air extérieur (code 5)");
  r.m9.alerts[0] = r.m9.alerts[1] = {};
  read_slots();
  assert(s_count.state == 0.0f && ts_last.state == "Aucune alerte" && ts_list.state == "Aucune alerte");

  // The same alert coming back later is a new one
  r.m9.alerts[0] = {5, 0, 4000};
  read_slots();
  assert(ev.trigger_count_ == 3);

  // Link lost: unknown, then the same alert is displayed again without a new event
  run_for(r.hub, 200000, 20);
  assert(std::isnan(s_count.state));
  read_slots();
  assert(s_count.state == 1.0f && ev.trigger_count_ == 3);

  // Full table: the text stays within the 255 characters of Home Assistant
  for (auto &a : r.m9.alerts) a = {34, 9, 5000};
  read_slots();
  assert(s_count.state == 16.0f && ts_list.state.size() <= 250);
  // Parameter meaning, as on the display
  auto text = [](uint8_t code, uint16_t param) {
    AlertEntry e;
    e.code = code;
    e.param = param;
    return describe_alert(e);
  };
  assert(text(45, 4) == "Appairage non effectué : électrolyseur Klereo 2 (code 45)");
  assert(text(45, 99) == "Appairage non effectué (code 45, paramètre 99)");
  assert(text(40, 14) == "Électrolyseur (code 40, paramètre 14)");
  assert(text(6, 0) == "Étalonnage : pH (code 6)" && text(36, 4) == "Limite d'injection journalière atteinte : désinfectant (code 36)");
  assert(text(1, 18) == "Capteur HS : redox (code 1)");
  assert(text(65, 0) == "Injection sans débit (code 65)" && text(68, 0) == "Alerte inconnue (code 68)");
  std::printf("[PASS] test_alert_slots\n");
}

static void test_m9_clock_offset() {
  const M9Clock ref = {true, 26, 12, 31, 23, 59, 50};
  assert(clock_difference_s({true, 27, 1, 1, 0, 0, 10}, ref) == 20);
  assert(clock_difference_s({true, 28, 3, 1, 0, 0, 0}, {true, 28, 2, 28, 0, 0, 0}) == 2 * 86400);
  assert(clock_difference_s({true, 27, 3, 1, 0, 0, 0}, {true, 27, 2, 28, 0, 0, 0}) == 86400);
  assert(clock_difference_s({true, 29, 1, 1, 0, 0, 0}, {true, 28, 12, 31, 0, 0, 0}) == 86400);

  for (AccessLevel lvl : {AccessLevel::CLIENT, AccessLevel::READONLY}) {
    Rig r(lvl);
    time::RealTimeClock rtc;
    sensor::Sensor s_off;
    r.hub.set_time(&rtc);
    r.hub.set_clock_offset_sensor(&s_off);
    r.hub.set_filter_m9_entities(false);
    r.hub.setup();
    auto run_linked = [&r](uint32_t seconds) {
      for (uint32_t s = 0; s < seconds; s += 100) {
        r.hear(build_read_out(1, 0));
        run_for(r.hub, 100000, 20);
      }
    };
    run_linked(200);
    assert(r.m9.clock_queries == 0);  // Home Assistant time not received yet
    rtc.value.year = 2026; rtc.value.month = 12; rtc.value.day_of_month = 18;
    rtc.value.hour = 23; rtc.value.minute = 33; rtc.value.second = 6;
    run_linked(200);
    if (lvl == AccessLevel::READONLY) {
      assert(r.m9.clock_queries == 0 && r.radio.tx_count == 0);
      continue;
    }
    assert(r.m9.clock_queries == 1 && s_off.state == 120.0f);
    run_linked(10000);
    assert(r.m9.clock_queries == 1);
    assert(r.hub.send_sync_clock());  // Read again right after a synchronisation
    run_linked(100);
    assert(r.m9.clock_queries == 2);
  }
  std::printf("[PASS] test_m9_clock_offset\n");
}

static void test_hybrid_electrolyser_and_output_times() {
  Rig r(AccessLevel::READONLY);
  sensor::Sensor today, total, ta, tr, gas, life, l_today, l_left, amps;
  r.hub.set_hybrid_today_ml_sensor(&today);
  r.hub.set_hybrid_total_liters_sensor(&total);
  r.hub.set_electrolyser_temp_a_sensor(&ta);
  r.hub.set_electrolyser_temp_r_sensor(&tr);
  r.hub.set_electrolyser_gas_sensor(&gas);
  r.hub.set_electrolyser_lifetime_sensor(&life);
  sensor::Sensor min_t;
  r.hub.set_electrolyser_min_temp_sensor(&min_t);
  r.hub.set_cell_current_sensor(&amps);
  r.hub.set_lighting_today_sensor(&l_today);
  r.hub.set_lighting_remaining_sensor(&l_left);
  r.hub.set_filter_m9_entities(false);
  r.hub.setup();
  r.m9.params[85] = 18;
  write_u16_le(r.m9.extra + 93, 200);
  write_u32_le(r.m9.extra + 95, 100000);
  r.m9.extra[100] = 15;
  r.m9.extra[102] = 0xFE;
  write_u16_le(r.m9.extra + 111, 7);
  write_u32_le(r.m9.extra + 121, 7200);
  r.hear(build_read_params(1, 64, 32));
  r.hear(build_read_extra_params(2, 0x5B, 16));
  r.hear(build_read_extra_params(3, 0x6B, 22));
  assert(today.state == 100.0f && total.state == 50.0f);
  assert(ta.state == 15.0f && tr.state == -2.0f && gas.state == 7.0f && life.state == 2.0f);
  // Cell current (@109, cA): a stopped cell reads a few cA of offset, shown as 0
  write_u16_le(r.m9.extra + 109, 6);
  r.hear(build_read_extra_params(6, 0x6B, 22));
  assert(amps.state == 0.0f);
  write_u16_le(r.m9.extra + 109, 520);
  r.hear(build_read_extra_params(7, 0x6B, 22));
  assert(std::fabs(amps.state - 5.2f) < 0.01f);
  // Elec_TempSecurity (@126, signed °C): the electrolyser stops below it; -128 means no limit
  r.m9.params[126] = 15;
  r.hear(build_read_params(4, 112, 16));
  assert(min_t.state == 15.0f);
  r.m9.params[126] = 0x80;
  r.hear(build_read_params(5, 112, 16));
  assert(std::isnan(min_t.state));

  auto hear_light = [&r](uint8_t mode, bool on, uint16_t timer) {
    std::vector<uint8_t> b(26, 0);
    b[0] = KLINK_KIND_RESP; b[2] = 22; b[3] = RESP_OUT; b[8] = on ? 1 : 0;
    put_out_mode(b.data(), mode);
    write_u16_le(b.data() + 10, 240);
    write_u16_le(b.data() + 12, timer);
    write_u32_le(b.data() + 18, 5400);
    r.radio.inject_rx_raw(encode_tx_after_sync(MOCK_M9_ADDR, MOCK_CONNECT_ADDR, b.data(), b.size(), 0x0000), -60);
    r.hub.loop();
  };
  hear_light(0x00, false, 240);  // Off: the M9 keeps the full duration there
  assert(l_today.state == 1.5f && l_left.state == 0.0f);
  hear_light(0x12, true, 37);
  assert(l_left.state == 37.0f);
  hear_light(0x10, true, 240);  // Manual mode: no countdown
  assert(l_left.state == 0.0f);
  run_for(r.hub, 181000, 50);
  assert(std::isnan(l_today.state) && std::isnan(l_left.state));  // Link lost
  AlertEntry leak;
  leak.valid = true;
  leak.code = 14;
  leak.param = 15;
  assert(describe_alert(leak) == "Fuite d'eau : débitmètre 1 (code 14)");
  std::printf("[PASS] test_hybrid_electrolyser_and_output_times\n");
}

static void test_contact_inputs() {
  // Bits of status_global and role fields, one by one
  {
    KlinkState st;
    const uint8_t bits[kInputCount] = {4, 10, 8, 9, 5, 11, 12, 2, 3};
    for (size_t i = 0; i < kInputCount; ++i) {
      st.status_global = 1u << bits[i];
      for (size_t j = 0; j < kInputCount; ++j) assert(st.input_active(static_cast<M9Input>(j)) == (i == j));
    }
    auto is = [&st](M9Input in, uint32_t probes, const char *want) {
      const char *got = st.input_role(in, probes);
      return want == nullptr ? got == nullptr : (got != nullptr && std::string(got) == want);
    };
    assert(is(M9Input::AB, 0, nullptr) && is(M9Input::GH, 0, nullptr) && is(M9Input::IJ, 0, nullptr));  // Nothing read yet
    assert(is(M9Input::YZ, 1u << 8, nullptr) && is(M9Input::YZ, 0, "Non utilisé"));
    const uint8_t cfg[4] = {0, 0, (2u << 0) | (3u << 3) | ((1u & 3u) << 6), (4u << 1)};
    st.store_params(164, cfg, 4);
    assert(is(M9Input::FLOW, 0, "Valide traitement") && is(M9Input::MC1, 0, "Valide analyse"));
    assert(is(M9Input::MC2, 0, "Protection pompe") && is(M9Input::AB, 0, "Couverture"));
    assert(is(M9Input::CD, 1u << 7, "Bidon désinfectant") && is(M9Input::CD, 1u << 6, "Non utilisé"));
    assert(is(M9Input::EF, 1u << 6, "Bidon pH") && is(M9Input::EF, 1u << 7, "Non utilisé"));
    assert(is(M9Input::YZ, 1u << 23, "Bidon floculant"));
    st.outs[0].valid = st.outs[5].valid = true;
    st.outs[0].flags = 0x1800;
    st.outs[5].flags = 0x19E0;
    assert(is(M9Input::GH, 0, "Va et vient") && is(M9Input::IJ, 0, "Relecture filtration"));
    st.probes[8].valid_cfg = true;
    st.probes[8].calib1 = 0x0080;
    assert(is(M9Input::YZ, 1u << 8, "Mouvement couverture") && is(M9Input::GH, 1u << 8, "Va et vient"));
    st.probes[8].calib1 = 0x00C0;
    assert(is(M9Input::YZ, 1u << 8, "Non utilisé") && is(M9Input::GH, 1u << 8, "Mouvement couverture"));
  }
  // Through the hub
  Rig r(AccessLevel::READONLY);
  binary_sensor::BinarySensor ab, yz;
  text_sensor::TextSensor flow_role, ab_role;
  r.hub.set_input_ab_binary_sensor(&ab);
  r.hub.set_input_yz_binary_sensor(&yz);
  r.hub.set_input_flow_role_text_sensor(&flow_role);
  r.hub.set_input_ab_role_text_sensor(&ab_role);
  r.hub.setup();
  r.m9.status = 0x00000400;
  write_u32_le(r.m9.params + 164, 0x08030000);
  r.hear({KLINK_KIND_REQ, 1, 0x00, CMD_KEEPALIVE});
  assert(ab.has_state() && ab.state && yz.has_state() && !yz.state);
  for (int i = 0; i < 26; ++i) {  // Until the hardware profile is saved
    r.hear(build_read_probe_val(1, 17));
    r.hear(build_read_out(1, 5));
    r.hear(build_read_extra_params(1, 0, 24));
    run_for(r.hub, 5000, 50);
  }
  if (!r.hub.saved_m9_hardware_profile().valid) r.hub.apply_detected_m9_hardware();
  assert(r.hub.saved_m9_hardware_profile().valid);
  r.hear(build_read_params(1, 160, 32));
  assert(flow_role.state == "Valide analyse" && ab_role.state == "Couverture");
  run_for(r.hub, 181000, 50);
  assert(!ab.has_state() && ab_role.state == "Couverture");  // The wiring role does not expire
  std::printf("[PASS] test_contact_inputs\n");
}

// The M9 never reports a suspension timer: the gateway counts down, and alert 34 tells whether one is running
static void test_suspension_countdown() {
  Rig r(AccessLevel::CLIENT);
  KlereoNumber ph_hold(&r.hub, KlereoNumberKind::PH_HOLD_HOURS), hold(&r.hub, KlereoNumberKind::TRAIT_HOLD_HOURS);
  r.hub.set_ph_hold_number(&ph_hold);
  r.hub.set_trait_hold_number(&hold);
  r.hub.set_filter_m9_entities(false);
  r.hub.setup();
  auto read_slots = [&r]() { for (int i = 0; i < 16; ++i) r.hear(build_read_alert(1, static_cast<uint8_t>(i))); };
  assert(!ph_hold.has_state() && !hold.has_state());
  read_slots();  // No alert 34: nothing is suspended
  assert(ph_hold.state == 0.0f && hold.state == 0.0f);

  ph_hold.make_call_value(24.0f);
  run_for(r.hub, 1500);
  assert(ph_hold.state == 24.0f && hold.state == 0.0f);
  read_slots();  // Alert list not refreshed yet: a fresh timer is kept
  assert(ph_hold.state == 24.0f);
  r.m9.alerts[0] = {34, 2, 100};
  run_for(r.hub, 3601000, 1000);
  read_slots();
  assert(ph_hold.state == 23.0f);

  r.m9.alerts[0] = {};  // Cancelled from the display
  read_slots();
  assert(ph_hold.state == 0.0f);

  for (int odd = 0; odd < 2; ++odd) {  // 1 h shows 1, never 2, whatever the time of the confirmation
    advance_mock_millis(static_cast<uint32_t>(odd));
    ph_hold.make_call_value(1.0f);
    run_for(r.hub, 1500);
    assert(ph_hold.state == 1.0f);
    ph_hold.make_call_value(0.0f);
    run_for(r.hub, 1500);
    assert(ph_hold.state == 0.0f);
  }
  hold.make_call_value(2.0f);  // Both: the pH one follows
  run_for(r.hub, 1500);
  assert(hold.state == 2.0f && ph_hold.state == 2.0f);
  r.m9.alerts[0] = {34, 0, 200};
  run_for(r.hub, 7240000, 1000);  // Refreshed every 30 s
  assert(hold.state == 0.0f && ph_hold.state == 0.0f);  // Over
  std::printf("[PASS] test_suspension_countdown\n");
}

int main() {
  test_contact_inputs();
  test_alert_slots();
  test_suspension_countdown();
  test_m9_clock_offset();
  test_hybrid_electrolyser_and_output_times();
  test_module_versions();
  test_installed_versions_from_session_frame();
  test_update_entities_hidden_until_version_known();
  test_write_cache_is_coherent();
  test_noisy_channel_still_transmits();
  test_output_is_read_again_after_a_command();
  test_timer_mode_switch();
  test_shock_treatment();
  test_backwash_starts_pump();
  test_schedules();
  test_failed_command_is_reported();
  test_safety_bounds_on_every_path();
  test_max_filter_time_in_quarter_hours();
  test_tx_queue_order_and_expiry();
  test_duty_cycle_limit();
  test_passive_frame_not_lost_and_radio_recovery();
  test_probe_burst_is_not_truncated();
  test_stale_measurements_become_unknown();
  test_dead_radio_does_not_freeze_measurements();
  test_daily_counters_and_pump_layout();
  test_discovery_ignores_neighbours();
  test_usb_key_is_confirmed_by_polling();
  test_standalone_mode_locked();
  test_discovery_mode_zero_tx();
  test_passive_rx_publishes_all_entities();
  test_rbac_and_eeprom_dedup();
  test_retries_watchdog_and_standalone();
  test_missing_sx1262_fails_gracefully();
  test_native_config_rbac_lock_and_updates();
  test_m9_hardware_auto_filtering();
  test_code_review_hardening();
  std::printf("ALL HUB EMULATOR INTEGRATION TESTS PASSED!\n");
  return 0;
}
