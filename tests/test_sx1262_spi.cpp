// Records the SPI traffic of the SX1262 driver and compares it with datasheet values.
#include <cassert>
#include <cstdio>
#include <vector>

#include "esphome/core/hal.h"
#include "sx1262_fsk.h"

using namespace esphome;
using namespace esphome::klereo_local;
using Bytes = std::vector<uint8_t>;

struct MockPin : public GPIOPin {
  bool digital_read() override { return level; }
  void digital_write(bool v) override { level = v; }
  bool level = false;
};

static bool sent(const Bytes &expected) {
  for (const auto &w : spi::mock_spi_log())
    if (w == expected) return true;
  return false;
}

static void test_begin_matches_datasheet() {
  spi::mock_spi_log().clear();
  Sx1262Fsk radio;
  radio.configure(Sx1262Config{});
  assert(radio.begin());
  assert(sent({0x8A, 0x00}));                                            // SetPacketType: GFSK
  assert(sent({0x86, 0x36, 0x43, 0xFB, 0xE7}));                          // 868.249 MHz
  assert(sent({0x8B, 0x01, 0x00, 0x00, 0x00, 0x0B, 0x00, 0x50, 0x48}));  // 15625 bd, RxBw 117.3 kHz, +/-19.6 kHz
  assert(sent({0x93, 0x40}));                                            // Fallback = FS
  assert(sent({0x95, 0x04, 0x07, 0x00, 0x01}));                          // PA config: SetTxParams is in real dBm
  assert(sent({0x8E, 14, 0x04}));                                        // +14 dBm, 200 us ramp
  assert(sent({0x0D, 0x08, 0xD8, 0x22 | 0x1E}));                         // TX clamp workaround (15.2)
  assert(sent({0x0D, 0x06, 0xC0, 0x55, 0x57, 0x55, 0x99}));              // Sync word
  assert(sent({0x96, 0x01}) && sent({0x9D, 0x01}));                      // DC-DC + DIO2 RF switch by default
  std::printf("[PASS] test_begin_matches_datasheet\n");
}

static void test_module_options() {
  spi::mock_spi_log().clear();
  MockPin txen, rxen;
  Sx1262Config cfg;
  cfg.use_dcdc = false;
  cfg.dio2_rf_switch = false;
  cfg.txen_pin = &txen;
  cfg.rxen_pin = &rxen;
  Sx1262Fsk radio;
  radio.configure(cfg);
  assert(radio.begin());
  assert(sent({0x96, 0x00}) && sent({0x9D, 0x00}));
  assert(radio.start_rx(240, 0));
  assert(rxen.level && !txen.level);
  const uint8_t payload[3] = {1, 2, 3};
  assert(radio.start_tx(payload, sizeof(payload)));
  assert(!rxen.level && txen.level);
  assert(sent({0x0E, 0x00, 1, 2, 3}));
  assert(spi::mock_spi_log().back() == Bytes({0x83, 0x00, 0x3E, 0x80}));  // SetTx comes last
  std::printf("[PASS] test_module_options\n");
}

// The M9 replies almost without silence: the preamble detector must be off in the reply window, and only there.
static void test_preamble_detector_is_off_for_replies() {
  Sx1262Fsk radio;
  radio.configure(Sx1262Config{});
  assert(radio.begin());
  const Bytes reply = {0x8C, 0x00, 32, 0x00, 32, 0x00, 0x00, 36, 0x01, 0x00};
  const Bytes passive = {0x8C, 0x00, 32, 0x04, 32, 0x00, 0x00, 240, 0x01, 0x00};
  spi::mock_spi_log().clear();
  assert(radio.start_rx(36, 60));
  assert(sent(reply) && !sent(passive));
  spi::mock_spi_log().clear();
  assert(radio.start_rx(240, 0));
  assert(sent(passive) && !sent(reply));
  std::printf("[PASS] test_preamble_detector_is_off_for_replies\n");
}

static void test_rssi_uses_sync_value() {
  Sx1262Fsk radio;
  radio.configure(Sx1262Config{});
  assert(radio.begin());
  spi::mock_spi_miso() = {0x00, 120, 220};  // RxStatus, RssiSync (-60 dBm), RssiAvg (-110 dBm, mostly noise)
  assert(radio.get_packet_rssi() == -60);
  std::printf("[PASS] test_rssi_uses_sync_value\n");
}

// A chip stuck on BUSY must be reported once, without blocking each following command for 50 ms.
static void test_stuck_busy_is_detected() {
  struct AdvancingBusy : public MockPin {
    bool digital_read() override {
      if (level) advance_mock_millis(1);
      return level;
    }
  } stuck;
  Sx1262Config cfg;
  cfg.busy_pin = &stuck;
  Sx1262Fsk radio;
  radio.configure(cfg);
  assert(radio.begin() && radio.is_healthy());
  stuck.level = true;
  radio.start_rx(240, 0);
  assert(!radio.is_healthy());
  const uint32_t t0 = millis();
  for (int i = 0; i < 20; ++i) radio.get_rssi_inst();
  assert(millis() == t0);
  assert(!radio.start_tx(reinterpret_cast<const uint8_t *>("x"), 1));
  stuck.level = false;
  assert(radio.begin() && radio.is_healthy());
  std::printf("[PASS] test_stuck_busy_is_detected\n");
}

// After a brownout the chip answers normally, but with its default settings: it would never receive anything again.
static void test_lost_configuration_is_detected() {
  Sx1262Fsk radio;
  assert(!radio.is_healthy());  // Never started, or begin() failed: must be retried
  radio.configure(Sx1262Config{});
  assert(radio.begin());
  spi::mock_spi_miso() = {0x55, 0x57, 0x55, 0x99};
  radio.check_configuration();
  assert(radio.is_healthy());
  spi::mock_spi_miso() = {0x97, 0x23, 0x52, 0x25};
  radio.check_configuration();
  assert(!radio.is_healthy());
  assert(radio.begin() && radio.is_healthy());
  std::printf("[PASS] test_lost_configuration_is_detected\n");
}

int main() {
  test_lost_configuration_is_detected();
  test_begin_matches_datasheet();
  test_module_options();
  test_preamble_detector_is_off_for_replies();
  test_rssi_uses_sync_value();
  test_stuck_busy_is_detected();
  std::printf("ALL SX1262 SPI TESTS PASSED!\n");
  return 0;
}
