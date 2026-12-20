#include "sx1262_fsk.h"
#include "klink_codec.h"

#include <cinttypes>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace klereo_local {

static const char *const TAG = "klereo_local.sx1262";

// SX1262 SPI opcodes
static constexpr uint8_t OP_SET_STANDBY = 0x80;
static constexpr uint8_t OP_SET_FS = 0xC1;
static constexpr uint8_t OP_SET_TX = 0x83;
static constexpr uint8_t OP_SET_RX = 0x82;
static constexpr uint8_t OP_SET_FALLBACK = 0x93;
static constexpr uint8_t OP_SET_PACKET_TYPE = 0x8A;
static constexpr uint8_t OP_SET_RF_FREQ = 0x86;
static constexpr uint8_t OP_SET_PA_CONFIG = 0x95;
static constexpr uint8_t OP_SET_TX_PARAMS = 0x8E;
static constexpr uint8_t OP_SET_BUF_BASE = 0x8F;
static constexpr uint8_t OP_SET_MOD_PARAMS = 0x8B;
static constexpr uint8_t OP_SET_PKT_PARAMS = 0x8C;
static constexpr uint8_t OP_SET_DIO_IRQ = 0x08;
static constexpr uint8_t OP_GET_IRQ_STATUS = 0x12;
static constexpr uint8_t OP_CLEAR_IRQ = 0x02;
static constexpr uint8_t OP_SET_DIO2_RF_SW = 0x9D;
static constexpr uint8_t OP_SET_DIO3_TCXO = 0x97;
static constexpr uint8_t OP_SET_REGULATOR = 0x96;
static constexpr uint8_t OP_CALIBRATE = 0x89;
static constexpr uint8_t OP_CALIBRATE_IMG = 0x98;
static constexpr uint8_t OP_WRITE_REG = 0x0D;
static constexpr uint8_t OP_READ_REG = 0x1D;
static constexpr uint8_t OP_WRITE_BUF = 0x0E;
static constexpr uint8_t OP_READ_BUF = 0x1E;
static constexpr uint8_t OP_GET_STATUS = 0xC0;
static constexpr uint8_t OP_GET_RSSI_INST = 0x15;
static constexpr uint8_t OP_GET_PKT_STATUS = 0x14;

bool Sx1262Fsk::wait_busy(uint32_t timeout_ms) {
  if (fault_) return false;  // Already stuck: do not stall loop() again until begin() is retried
  if (cfg_.busy_pin == nullptr) {
    esphome::delayMicroseconds(200);
    return true;
  }
  uint32_t start = esphome::millis();
  while (cfg_.busy_pin->digital_read()) {
    if (esphome::millis() - start > timeout_ms) {
      ESP_LOGW(TAG, "SX1262 BUSY timeout (%" PRIu32 " ms)", timeout_ms);
      fault_ = true;
      return false;
    }
    esphome::delayMicroseconds(20);
  }
  return true;
}

void Sx1262Fsk::write_cmd(uint8_t op, const uint8_t *args, size_t len) {
  if (!wait_busy()) return;
  this->enable();
  this->write_byte(op);
  if (args != nullptr && len > 0) {
    this->write_array(args, len);
  }
  this->disable();
}

void Sx1262Fsk::read_cmd(uint8_t op, uint8_t *out, size_t len) {
  if (!wait_busy()) return;
  this->enable();
  this->write_byte(op);
  this->write_byte(0x00);  // Status dummy byte
  for (size_t i = 0; i < len; ++i) {
    out[i] = this->read_byte();
  }
  this->disable();
}

void Sx1262Fsk::write_reg(uint16_t addr, const uint8_t *data, size_t len) {
  if (!wait_busy()) return;
  this->enable();
  this->write_byte(OP_WRITE_REG);
  this->write_byte(static_cast<uint8_t>((addr >> 8) & 0xFFu));
  this->write_byte(static_cast<uint8_t>(addr & 0xFFu));
  this->write_array(data, len);
  this->disable();
}

uint8_t Sx1262Fsk::read_reg(uint16_t addr) {
  if (!wait_busy()) return 0;
  this->enable();
  this->write_byte(OP_READ_REG);
  this->write_byte(static_cast<uint8_t>((addr >> 8) & 0xFFu));
  this->write_byte(static_cast<uint8_t>(addr & 0xFFu));
  this->write_byte(0x00);  // NOP status byte
  uint8_t v = this->read_byte();
  this->disable();
  return v;
}

void Sx1262Fsk::set_antenna_path(bool tx) {
  if (cfg_.rxen_pin != nullptr) cfg_.rxen_pin->digital_write(!tx);
  if (cfg_.txen_pin != nullptr) cfg_.txen_pin->digital_write(tx);
}

void Sx1262Fsk::set_packet_params(uint16_t preamble_bits, uint8_t payload_len, bool detect_preamble) {
  // PreambleLength(2), PreambleDetectorLength(1)=8b(0x04) or OFF(0x00), SyncWordLength(1)=32b,
  // AddrComp(1)=0x00(OFF), PacketType(1)=0x00(Fixed), PayloadLength(1), CrcType(1)=0x01(OFF), Whitening(1)=0x00(OFF)
  uint8_t args[9] = {
      static_cast<uint8_t>((preamble_bits >> 8) & 0xFFu),
      static_cast<uint8_t>(preamble_bits & 0xFFu),
      static_cast<uint8_t>(detect_preamble ? 0x04 : 0x00),
      32,    // Sync word: 32 bits (0x55575599)
      0x00,  // Address filtering OFF
      0x00,  // Fixed length packet
      payload_len,
      0x01,  // CRC OFF (verified in software after Manchester decoding)
      0x00,  // Whitening OFF
  };
  write_cmd(OP_SET_PKT_PARAMS, args, sizeof(args));
}

bool Sx1262Fsk::begin() {
  if (!spi_ready_) {
    this->spi_setup();
    spi_ready_ = true;
  }
  fault_ = false;
  initialized_ = false;

  if (cfg_.busy_pin != nullptr) {
    cfg_.busy_pin->setup();
  }
  if (cfg_.dio1_pin != nullptr) {
    cfg_.dio1_pin->setup();
  }
  if (cfg_.rf_switch_pin != nullptr) {
    cfg_.rf_switch_pin->setup();
    cfg_.rf_switch_pin->digital_write(true);  // Required HIGH on Seeed Wio-SX1262 (GPIO38)
  }
  if (cfg_.txen_pin != nullptr) cfg_.txen_pin->setup();
  if (cfg_.rxen_pin != nullptr) cfg_.rxen_pin->setup();
  set_antenna_path(false);
  if (cfg_.reset_pin != nullptr) {
    cfg_.reset_pin->setup();
    cfg_.reset_pin->digital_write(false);
    esphome::delay(5);
    cfg_.reset_pin->digital_write(true);
    esphome::delay(10);
  }

  if (!wait_busy(100)) {
    ESP_LOGE(TAG, "SX1262 not responding on BUSY pin after reset");
    return false;
  }

  // Standby RC
  uint8_t stby_rc = 0x00;
  write_cmd(OP_SET_STANDBY, &stby_rc, 1);

  // Check chip status over SPI
  uint8_t status = 0;
  wait_busy();
  this->enable();
  this->write_byte(OP_GET_STATUS);
  status = this->read_byte();
  this->disable();
  if (status == 0x00 || status == 0xFF) {
    ESP_LOGE(TAG, "SX1262 SPI probe failed (status=0x%02X)", status);
    return false;
  }

  // DC-DC (default) or LDO-only regulator
  uint8_t reg_dcdc = cfg_.use_dcdc ? 0x01 : 0x00;
  write_cmd(OP_SET_REGULATOR, &reg_dcdc, 1);

  // DIO2 as RF switch control
  uint8_t dio2_en = cfg_.dio2_rf_switch ? 0x01 : 0x00;
  write_cmd(OP_SET_DIO2_RF_SW, &dio2_en, 1);

  // Optional DIO3 TCXO control (1.8 V on Wio-SX1262, 5 ms stabilization = 320 * 15.625 us)
  if (cfg_.tcxo_voltage != TcxoVoltage::NONE) {
    uint8_t tcxo[4] = {static_cast<uint8_t>(cfg_.tcxo_voltage), 0x00, 0x01, 0x40};
    write_cmd(OP_SET_DIO3_TCXO, tcxo, sizeof(tcxo));
    esphome::delay(10);
  }

  // Full calibration + 863-870 MHz image calibration
  uint8_t cal_all = 0x7F;
  write_cmd(OP_CALIBRATE, &cal_all, 1);
  if (!wait_busy(100)) return false;

  uint8_t cal_img[2] = {0xD7, 0xDB};
  write_cmd(OP_CALIBRATE_IMG, cal_img, 2);
  if (!wait_busy(100)) return false;

  // Set 2-FSK packet type
  uint8_t pkt_fsk = 0x00;
  write_cmd(OP_SET_PACKET_TYPE, &pkt_fsk, 1);

  // RF frequency: RfFreq = round(freq_hz * 2^25 / 32e6) -> 868.249 MHz = 0x3643FBE7
  uint32_t rf_word = static_cast<uint32_t>((static_cast<uint64_t>(cfg_.frequency_hz) << 25) / 32000000ULL);
  uint8_t freq_args[4] = {
      static_cast<uint8_t>((rf_word >> 24) & 0xFFu),
      static_cast<uint8_t>((rf_word >> 16) & 0xFFu),
      static_cast<uint8_t>((rf_word >> 8) & 0xFFu),
      static_cast<uint8_t>(rf_word & 0xFFu),
  };
  write_cmd(OP_SET_RF_FREQ, freq_args, 4);

  // PA config & TX power (clamped to SRD 868 safe range -9..+14 dBm by default, max +22)
  int8_t pwr = cfg_.tx_power_dbm;
  if (pwr < -9) pwr = -9;
  if (pwr > 22) pwr = 22;
  // paDutyCycle=4 / hpMax=7 is the only PA setting where SetTxParams is the real output power in dBm. The reduced
  // "+14 dBm" row of the datasheet (2/2) expects SetTxParams(+22): with 14 it only outputs about +6 dBm.
  uint8_t pa_args[4] = {0x04, 0x07, 0x00, 0x01};
  write_cmd(OP_SET_PA_CONFIG, pa_args, 4);
  uint8_t tx_params[2] = {static_cast<uint8_t>(pwr), 0x04};  // 200 us ramp
  write_cmd(OP_SET_TX_PARAMS, tx_params, 2);

  // Datasheet 15.2: relax the TX clamp so the PA is not limited on antenna mismatch
  uint8_t tx_clamp = static_cast<uint8_t>(read_reg(0x08D8) | 0x1Eu);
  write_reg(0x08D8, &tx_clamp, 1);

  // Auto-fallback to FS mode (0x40; 0x30 would be STDBY_XOSC) after TX/RX for ultra-fast <150 us TX -> RX turnaround
  uint8_t fb_fs = 0x40;
  write_cmd(OP_SET_FALLBACK, &fb_fs, 1);

  // Buffer base addresses (0x00, 0x00 -> full 256-byte buffer in half-duplex)
  uint8_t buf_base[2] = {0x00, 0x00};
  write_cmd(OP_SET_BUF_BASE, buf_base, 2);

  // Modulation params:
  // BR = 32 * 32 MHz / 15625 = 65536 = 0x010000 (0.000% exact!)
  // PulseShape = 0x00 (pure 2-FSK, no Gaussian)
  // RxBandwidth = cfg_.rx_bandwidth (default 0x0B = 117.3 kHz DSB)
  // Fdev = round(19600 * 2^25 / 32 MHz) = 20552 = 0x005048 (±19.600 kHz, as measured on the M9 and the Connect)
  uint8_t mod_args[8] = {0x01, 0x00, 0x00, 0x00, cfg_.rx_bandwidth, 0x00, 0x50, 0x48};
  write_cmd(OP_SET_MOD_PARAMS, mod_args, sizeof(mod_args));

  // 32-bit K-Link Hardware Sync Word: 0x55 0x57 0x55 0x99 (preamble end + "111" + Manchester(0xF5))
  write_reg(0x06C0, KLINK_SYNC_WORD, 4);

  // Map TxDone, RxDone, SyncWordValid, Timeout to DIO1
  uint16_t irq_mask = IRQ_TX_DONE | IRQ_RX_DONE | IRQ_SYNC_WORD_VALID | IRQ_TIMEOUT;
  uint8_t irq_args[8] = {
      static_cast<uint8_t>(irq_mask >> 8), static_cast<uint8_t>(irq_mask & 0xFFu),
      static_cast<uint8_t>(irq_mask >> 8), static_cast<uint8_t>(irq_mask & 0xFFu),
      0x00, 0x00, 0x00, 0x00,
  };
  write_cmd(OP_SET_DIO_IRQ, irq_args, sizeof(irq_args));
  clear_irq_status(0xFFFF);
  if (fault_) return false;

  initialized_ = true;
  ESP_LOGI(TAG, "SX1262 initialized: 2-FSK %.3f MHz, 15625.0 sym/s, +/-19.6 kHz, SW=55575599, TX=%d dBm (status=0x%02X)",
           cfg_.frequency_hz / 1e6f, pwr, status);
  return true;
}

void Sx1262Fsk::check_configuration() {
  for (uint8_t i = 0; i < 4; ++i) {
    if (read_reg(static_cast<uint16_t>(0x06C0u + i)) != KLINK_SYNC_WORD[i]) {
      fault_ = true;
      return;
    }
  }
}

void Sx1262Fsk::set_standby() {
  uint8_t rc = 0x00;
  write_cmd(OP_SET_STANDBY, &rc, 1);
}

void Sx1262Fsk::set_fs() { write_cmd(OP_SET_FS); }

uint16_t Sx1262Fsk::get_irq_status() {
  uint8_t b[2] = {};
  read_cmd(OP_GET_IRQ_STATUS, b, 2);
  return (static_cast<uint16_t>(b[0]) << 8) | b[1];
}

void Sx1262Fsk::clear_irq_status(uint16_t mask) {
  uint8_t b[2] = {static_cast<uint8_t>(mask >> 8), static_cast<uint8_t>(mask & 0xFFu)};
  write_cmd(OP_CLEAR_IRQ, b, 2);
}

bool Sx1262Fsk::start_rx(uint8_t payload_len, uint32_t timeout_ms) {
  if (!initialized_) return false;
  set_antenna_path(false);
  // A timeout means we wait for the M9 reply to our own frame. It starts ~0.26 ms after our last data bit, while
  // our end-of-packet byte is still on air: skip the preamble detector (~0.5 ms gained), the 32-bit sync word is enough.
  set_packet_params(32, payload_len, timeout_ms == 0);
  clear_irq_status(0xFFFF);
  uint32_t t = (timeout_ms == 0) ? 0xFFFFFFu : (timeout_ms * 64u);
  if (timeout_ms != 0 && t > 0xFFFFFEu) t = 0xFFFFFEu;
  uint8_t args[3] = {
      static_cast<uint8_t>((t >> 16) & 0xFFu),
      static_cast<uint8_t>((t >> 8) & 0xFFu),
      static_cast<uint8_t>(t & 0xFFu),
  };
  write_cmd(OP_SET_RX, args, 3);
  return true;
}

bool Sx1262Fsk::read_rx_buffer(uint8_t *out, uint8_t len, uint8_t offset) {
  if (!initialized_ || out == nullptr || len == 0 || !wait_busy()) return false;
  this->enable();
  this->write_byte(OP_READ_BUF);
  this->write_byte(offset);
  this->write_byte(0x00);  // NOP status byte
  this->read_array(out, len);  // One transfer: byte by byte, 64 bytes take almost 1 ms
  this->disable();
  return true;
}

int8_t Sx1262Fsk::get_packet_rssi() {
  uint8_t b[3] = {};
  read_cmd(OP_GET_PKT_STATUS, b, 3);
  // b[1] = RssiSync, latched on the sync word. b[2] = RssiAvg spans the whole fixed-length payload, i.e. mostly
  // noise after a short K-Link frame.
  return static_cast<int8_t>(-(static_cast<int>(b[1]) / 2));
}

int8_t Sx1262Fsk::get_rssi_inst() {
  uint8_t b = 200;
  read_cmd(OP_GET_RSSI_INST, &b, 1);
  return static_cast<int8_t>(-(static_cast<int>(b) / 2));
}

bool Sx1262Fsk::start_tx(const uint8_t *tx_raw, uint8_t tx_len) {
  if (!initialized_ || tx_raw == nullptr || tx_len == 0) return false;

  // Move to FS mode first for fastest TX launch
  set_fs();
  set_packet_params(32, tx_len, true);

  // Load TX buffer at offset 0
  if (!wait_busy()) return false;
  this->enable();
  this->write_byte(OP_WRITE_BUF);
  this->write_byte(0x00);
  this->write_array(tx_raw, tx_len);
  this->disable();

  clear_irq_status(0xFFFF);
  set_antenna_path(true);
  uint8_t tx_timeout[3] = {0x00, 0x3E, 0x80};  // 250 ms safety timeout
  write_cmd(OP_SET_TX, tx_timeout, 3);
  return !fault_;
}

}  // namespace klereo_local
}  // namespace esphome
