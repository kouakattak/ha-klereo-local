#pragma once

#include <cstddef>
#include <cstdint>

#include "esphome/components/spi/spi.h"
#include "esphome/core/gpio.h"

namespace esphome {
namespace klereo_local {

enum class TcxoVoltage : uint8_t {
  NONE = 0xFF,
  V1_6 = 0x00,
  V1_7 = 0x01,
  V1_8 = 0x02,  // Seeed Wio-SX1262 (SKU 102010611)
  V2_2 = 0x03,
  V2_4 = 0x04,
  V2_7 = 0x05,
  V3_0 = 0x06,
  V3_3 = 0x07,
};

struct Sx1262Config {
  esphome::GPIOPin *dio1_pin = nullptr;
  esphome::GPIOPin *busy_pin = nullptr;
  esphome::GPIOPin *reset_pin = nullptr;
  esphome::GPIOPin *rf_switch_pin = nullptr;  // Optional (GPIO38 HIGH on Wio-SX1262)
  TcxoVoltage tcxo_voltage = TcxoVoltage::V1_8;
  int8_t tx_power_dbm = 14;
  uint32_t frequency_hz = 868249000;
  uint8_t rx_bandwidth = 0x0B;  // DSB: 0x0B = 117.3 kHz (0x13 = 93.8, 0x12 = 187.2, 0x0A = 234.3 kHz)
  bool dio2_rf_switch = true;   // DIO2 drives the antenna switch (Wio-SX1262, Waveshare)
  bool use_dcdc = true;         // false = LDO only, for modules without the DC-DC inductor
  esphome::GPIOPin *txen_pin = nullptr;  // Optional external PA/LNA switch (e.g. Ebyte E22)
  esphome::GPIOPin *rxen_pin = nullptr;
};

// Abstract radio interface allowing unit/integration emulation without hardware SPI.
class IKlinkRadio {
 public:
  virtual ~IKlinkRadio() = default;
  virtual void configure(const Sx1262Config &cfg) = 0;
  virtual bool begin() = 0;
  virtual bool start_rx(uint8_t payload_len = 240, uint32_t timeout_ms = 0) = 0;
  virtual void set_standby() = 0;
  virtual void set_fs() = 0;
  virtual uint16_t get_irq_status() = 0;
  virtual void clear_irq_status(uint16_t mask = 0xFFFF) = 0;
  virtual bool dio1_high() const = 0;
  virtual bool read_rx_buffer(uint8_t *out, uint8_t len, uint8_t offset = 0) = 0;
  virtual int8_t get_packet_rssi() = 0;
  virtual int8_t get_rssi_inst() = 0;
  // Launch a transmission and return immediately (IRQ_TX_DONE is raised on completion).
  virtual bool start_tx(const uint8_t *tx_raw, uint8_t tx_len) = 0;
  // False once the chip stopped answering on BUSY: begin() must be called again.
  virtual bool is_healthy() const = 0;
  // Detect a chip that restarted on its own (brownout) and lost its settings: is_healthy() then becomes false.
  virtual void check_configuration() {}
};

// Pure ESPHome/ESP-IDF SX1262 2-FSK driver for Klereo K-Link 868 MHz (no Arduino/RadioLib dependency).
class Sx1262Fsk : public IKlinkRadio,
                  public esphome::spi::SPIDevice<esphome::spi::BIT_ORDER_MSB_FIRST, esphome::spi::CLOCK_POLARITY_LOW,
                                                 esphome::spi::CLOCK_PHASE_LEADING, esphome::spi::DATA_RATE_8MHZ> {
 public:
  void configure(const Sx1262Config &cfg) override { cfg_ = cfg; }

  // Initialize hardware (reset, TCXO, RF switch, calibration, 2-FSK K-Link registers).
  bool begin() override;

  // Start RX mode with fixed payload length (0 timeout_ms = continuous RX).
  bool start_rx(uint8_t payload_len = 240, uint32_t timeout_ms = 0) override;

  // Put transceiver into Standby (RC) or FS mode.
  void set_standby() override;
  void set_fs() override;

  // IRQ & status helpers
  uint16_t get_irq_status() override;
  void clear_irq_status(uint16_t mask = 0xFFFF) override;
  bool dio1_high() const override { return cfg_.dio1_pin != nullptr && cfg_.dio1_pin->digital_read(); }

  // Read RX buffer (from offset 0) and get last packet RSSI (dBm)
  bool read_rx_buffer(uint8_t *out, uint8_t len, uint8_t offset = 0) override;
  int8_t get_packet_rssi() override;
  int8_t get_rssi_inst() override;

  // Transmit raw payload (after hardware Preamble + Sync Word 0x55575599). The chip falls back to FS on TxDone, so
  // a start_rx() right after IRQ_TX_DONE (~100-150 us) catches the M9 reply (~260 us after the last data bit, 2.1 ms preamble).
  bool start_tx(const uint8_t *tx_raw, uint8_t tx_len) override;
  bool is_healthy() const override { return initialized_ && !fault_; }
  void check_configuration() override;

  static constexpr uint16_t IRQ_TX_DONE = 0x0001;
  static constexpr uint16_t IRQ_RX_DONE = 0x0002;
  static constexpr uint16_t IRQ_PREAMBLE_DETECTED = 0x0004;
  static constexpr uint16_t IRQ_SYNC_WORD_VALID = 0x0008;
  static constexpr uint16_t IRQ_TIMEOUT = 0x0200;

 private:
  bool wait_busy(uint32_t timeout_ms = 50);
  void write_cmd(uint8_t op, const uint8_t *args = nullptr, size_t len = 0);
  void read_cmd(uint8_t op, uint8_t *out, size_t len);
  void write_reg(uint16_t addr, const uint8_t *data, size_t len);
  uint8_t read_reg(uint16_t addr);
  void set_antenna_path(bool tx);
  void set_packet_params(uint16_t preamble_bits, uint8_t payload_len, bool detect_preamble);

  Sx1262Config cfg_;
  bool initialized_ = false;
  bool fault_ = false;
  bool spi_ready_ = false;
};

}  // namespace klereo_local
}  // namespace esphome
