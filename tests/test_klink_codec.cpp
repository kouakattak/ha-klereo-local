#include "../esphome/components/klereo_local/klink_codec.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace esphome::klereo_local;

static std::vector<uint8_t> hex_to_bytes(const std::string &hex) {
  std::vector<uint8_t> out;
  std::istringstream iss(hex);
  std::string tok;
  while (iss >> tok) {
    out.push_back(static_cast<uint8_t>(std::stoul(tok, nullptr, 16)));
  }
  return out;
}

static void test_manchester_roundtrip() {
  for (int b = 0; b < 256; ++b) {
    uint8_t hi = 0, lo = 0, dec = 0;
    manchester_encode_byte(static_cast<uint8_t>(b), hi, lo);
    assert(manchester_decode_byte(hi, lo, dec));
    assert(dec == static_cast<uint8_t>(b));
  }
  // Verify exact Manchester encoding of 0xF5 (1111 0101 -> 01010101 10011001 = 0x55 0x99)
  uint8_t hi = 0, lo = 0;
  manchester_encode_byte(0xF5, hi, lo);
  assert(hi == 0x55 && lo == 0x99);

  // Violation detection (00 or 11 pair)
  uint8_t dummy = 0;
  assert(!manchester_decode_byte(0x00, 0x55, dummy));
  assert(!manchester_decode_byte(0x55, 0xFF, dummy));
  printf("[PASS] test_manchester_roundtrip\n");
}

static void test_tx_rx_and_dual_frame_scanner() {
  // Build SetOut light_on (0x112233 -> 0xAABBCC)
  auto body_q = build_set_out(0xC1, 0x00, 0x00, 0x01);
  auto raw_q = encode_tx_after_sync(0x112233, 0xAABBCC, body_q.data(), body_q.size(), 0x0043);

  Frame fq;
  size_t consumed = 0;
  assert(decode_raw_after_sync(raw_q.data(), raw_q.size(), fq, &consumed));
  assert(fq.valid && fq.is_request());
  assert(fq.src == 0x112233 && fq.dst == 0xAABBCC);
  assert(fq.cnt == 0xC1 && fq.cmd == CMD_SET_OUT);
  assert(fq.args()[0] == 0x00 && fq.args()[1] == 0x10 && fq.args()[2] == 0xC0);

  // Build simulated ACK 0x84 response shifted by 3 bits after a short gap (simulates tight Q + 0.25 ms + R in 1 RX buffer!)
  std::vector<uint8_t> body_r = {KLINK_KIND_RESP, 0xC1, 0x00, RESP_ACK_OK};
  auto raw_r = encode_tx_after_sync(0xAABBCC, 0x112233, body_r.data(), body_r.size(), 0x0000);

  // Concatenate: raw_q + 3 preamble bits + SyncWord 0x55575599 + raw_r (shifted by 3 bits!)
  std::vector<uint8_t> bits;
  auto push_bytes = [&](const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; ++i)
      for (int k = 7; k >= 0; --k) bits.push_back((p[i] >> k) & 1u);
  };
  push_bytes(raw_q.data(), raw_q.size());
  // Add 5 gap/preamble bits (non-byte-aligned!)
  bits.push_back(1);
  bits.push_back(0);
  bits.push_back(1);
  bits.push_back(0);
  bits.push_back(1);
  push_bytes(KLINK_SYNC_WORD, 4);
  push_bytes(raw_r.data(), raw_r.size());
  while (bits.size() % 8 != 0) bits.push_back(0);

  std::vector<uint8_t> buf(bits.size() / 8, 0);
  for (size_t i = 0; i < bits.size(); ++i) {
    if (bits[i]) buf[i / 8] |= static_cast<uint8_t>(1u << (7 - (i % 8)));
  }

  auto frames = scan_raw_rx_buffer(buf.data(), buf.size());
  assert(frames.size() == 2);
  assert(frames[0].is_request() && frames[0].cmd == CMD_SET_OUT && frames[0].src == 0x112233);
  assert(frames[1].is_response() && frames[1].cmd == RESP_ACK_OK && frames[1].src == 0xAABBCC && frames[1].cnt == 0xC1);
  printf("[PASS] test_tx_rx_and_dual_frame_scanner (bit-shifted Q+R pair decoded)\n");
}

static void test_rbac_matrix() {
  // Readonly blocks everything
  assert(!check_access(AccessLevel::READONLY, required_level_for_set_out(0, 0)));
  // Client (10): lighting OK, ConsigneEau OK, ConsignePH/Redox BLOCKED, chemical output BLOCKED
  assert(check_access(AccessLevel::CLIENT, required_level_for_set_out(0, 0)));
  assert(check_access(AccessLevel::CLIENT, required_level_for_param(18)));  // ConsigneEau
  assert(!check_access(AccessLevel::CLIENT, required_level_for_param(10))); // ConsignePH
  assert(!check_access(AccessLevel::CLIENT, required_level_for_param(14))); // ConsigneRedox
  assert(!check_access(AccessLevel::CLIENT, required_level_for_set_out(3, 5)));  // Shock/Disinfectant
  // Advanced (16): ConsignePH & ConsigneRedox OK, VolumeEau & VF1% BLOCKED
  assert(check_access(AccessLevel::ADVANCED, required_level_for_param(10)));
  assert(check_access(AccessLevel::ADVANCED, required_level_for_param(14)));
  assert(!check_access(AccessLevel::ADVANCED, required_level_for_param(2)));  // VolumeEau (18)
  assert(!check_access(AccessLevel::ADVANCED, required_level_for_extra_param(3)));  // VF1Map (20)
  // Piscinier (18): VolumeEau, VFOutsCount, chemical outputs OK; VF1% BLOCKED
  assert(check_access(AccessLevel::PISCINIER, required_level_for_param(2)));
  assert(check_access(AccessLevel::PISCINIER, required_level_for_extra_param(1)));
  assert(check_access(AccessLevel::PISCINIER, required_level_for_set_out(3, 5)));
  assert(!check_access(AccessLevel::PISCINIER, required_level_for_extra_param(3)));
  // Expert (20): VF1%, VFSpeed func 1 (Regul On) OK; VFSpeed func 16 (Protection) SAV-only!
  assert(check_access(AccessLevel::EXPERT, required_level_for_extra_param(3)));
  assert(check_access(AccessLevel::EXPERT, required_level_for_vf_function(1)));
  assert(!check_access(AccessLevel::EXPERT, required_level_for_vf_function(16)));
  assert(!check_access(AccessLevel::EXPERT, required_level_for_extra_param(2)));  // VF0Map (30)
  // SAV (30): Protection/Mesure, VF0Map, SetSeuils OK; AdPH* BE-only!
  assert(check_access(AccessLevel::SAV, required_level_for_vf_function(16)));
  assert(check_access(AccessLevel::SAV, required_level_for_extra_param(2)));
  assert(check_access(AccessLevel::SAV, required_level_for_installer_sub(0x06)));
  assert(!check_access(AccessLevel::SAV, required_level_for_extra_param(195)));  // AdPHT1 (40)
  // BE (40): everything allowed
  assert(check_access(AccessLevel::BE, required_level_for_extra_param(195)));
  printf("[PASS] test_rbac_matrix\n");
}

// Replies of a real M9 while its lighting and its pump were switched
static void test_real_output_states() {
  KlinkState st;
  auto hear = [&st](const char *hex) {
    auto body = hex_to_bytes(hex);
    auto raw = encode_tx_after_sync(0xAABBCC, 0x112233, body.data(), body.size(), 0x0000);
    Frame f;
    assert(decode_raw_after_sync(raw.data(), raw.size(), f) && st.apply_frame(f));
  };
  auto out = [&st](int i, uint8_t mode, bool on, uint8_t map) {
    return st.outs[i].mode == mode && st.outs[i].is_on() == on && st.outs[i].map == map;
  };
  const std::string tail = "18 F0 00 F0 00 25 05 00 00 00 00 00 00 00 00 01 00";
  hear(("54 42 16 96 00 00 00 40 00 " + tail).c_str());
  assert(out(0, 0x00, false, 0));
  hear(("54 42 16 96 00 08 00 40 01 " + tail).c_str());  // Manual, on
  assert(out(0, 0x10, true, 0));
  hear(("54 42 16 96 00 02 00 40 00 " + tail).c_str());  // Timer, waiting
  assert(out(0, 0x02, false, 0));
  hear(("54 42 16 96 00 0A 00 40 01 " + tail).c_str());  // Timer, running
  assert(out(0, 0x12, true, 0));
  hear(("54 42 16 96 00 09 00 40 01 " + tail).c_str());  // Time slots
  assert(out(0, 0x11, true, 0));
  hear(("54 42 16 96 00 08 00 C0 01 " + tail).c_str());  // Pulse
  assert(out(0, 0x18, true, 0));
  hear("54 42 16 96 01 08 21 40 AB 02 05 00 05 00 B9 D6 FC 00 98 26 00 00 00 00 01 00");  // Pump forced
  assert(out(1, 0x10, true, 1));

  // Acknowledgement of a command: the 16 outputs
  hear("54 41 40 AE 01 18 00 92 AB 02 21 90 00 00 02 83 02 20 1F 03 00 00 1F 83 E0 19 05 80 00 18 06 80 00 18 07 80 "
       "00 04 08 00 00 18 08 80 00 18 02 00 00 18 03 00 00 18 01 00 00 18 04 00 00 18 00 00 02 00 03 83");
  assert(out(0, 0x12, true, 0) && out(1, 0x10, true, 1) && out(2, 0x03, false, 2) && out(3, 0x03, false, 31));
  assert(st.outs[0].flags == 0x1801 && st.outs[3].flags == 0x2002 && st.outs[5].flags == 0x19E0);
  printf("[PASS] test_real_output_states\n");
}

static void test_replay_fixture_file(const char *path) {
  std::ifstream in(path);
  if (!in.is_open()) {
    printf("[SKIP] Fixture not found: %s\n", path);
    return;
  }
  KlinkState st;
  std::string line;
  int resp_count = 0, applied = 0;
  while (std::getline(in, line)) {
    auto pos = line.find("bodyOK:");
    if (pos == std::string::npos) continue;
    bool is_r = line.find(" R ") != std::string::npos;
    if (!is_r) continue;
    std::string hex = line.substr(pos + 7);
    auto bar = hex.find('|');
    if (bar != std::string::npos) hex = hex.substr(0, bar);
    auto body = hex_to_bytes(hex);
    if (body.size() < 5) continue;

    // Wrap into synthetic wire frame with anonymized addresses & verify decode_raw_after_sync round-trip!
    auto raw = encode_tx_after_sync(0xAABBCC, 0x112233, body.data(), body.size() - 1, 0x0000);
    Frame f;
    assert(decode_raw_after_sync(raw.data(), raw.size(), f));
    assert(f.valid && f.is_response() && f.body_len == body.size());
    assert(std::memcmp(f.body, body.data(), body.size()) == 0);
    resp_count++;
    if (st.apply_frame(f)) applied++;
  }
  assert(resp_count > 50);
  assert(applied == resp_count);
  assert(st.probes[16].valid_val && st.probes[17].valid_val && st.probes[18].valid_val);
  assert(st.outs[0].valid && st.outs[2].valid && st.outs[5].valid);
  assert(st.has_param_range(10, 8));
  assert(st.ph_setpoint() >= 6.0f && st.ph_setpoint() <= 8.5f);
  assert(st.redox_setpoint() >= 400.0f && st.redox_setpoint() <= 950.0f);
  assert(st.pump_speed_count() <= 4);
  assert(st.plan_vf_valid && st.session_valid);
  printf("[PASS] test_replay_fixture_file: %d/%d real frames decoded & verified (pH=%.1f, Redox=%.0f, VF=%u/%u/%u/%u%%)\n",
         applied, resp_count, st.ph_setpoint(), st.redox_setpoint(),
         st.vf_percent(1), st.vf_percent(2), st.vf_percent(3), st.vf_percent(4));
}

int main(int argc, char **argv) {
  test_manchester_roundtrip();
  test_tx_rx_and_dual_frame_scanner();
  test_rbac_matrix();
  test_real_output_states();
  if (argc > 1) {
    test_replay_fixture_file(argv[1]);
  }
  printf("ALL KLINK CODEC TESTS PASSED!\n");
  return 0;
}
