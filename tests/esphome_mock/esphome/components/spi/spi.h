#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace esphome {
namespace spi {
enum SPIBitOrder { BIT_ORDER_MSB_FIRST };
enum SPIClockPolarity { CLOCK_POLARITY_LOW };
enum SPIClockPhase { CLOCK_PHASE_LEADING };
enum SPIDataRate { DATA_RATE_8MHZ };

// Every chip-select window is recorded so tests can compare the driver with the SX1262 datasheet.
inline std::vector<std::vector<uint8_t>> &mock_spi_log() {
  static std::vector<std::vector<uint8_t>> log;
  return log;
}
inline std::vector<uint8_t> &mock_spi_miso() {  // Bytes returned by read_byte(), 0x22 (STDBY_RC) when empty
  static std::vector<uint8_t> miso;
  return miso;
}

template<SPIBitOrder, SPIClockPolarity, SPIClockPhase, SPIDataRate>
class SPIDevice {
 public:
  void spi_setup() {}
  void enable() { mock_spi_log().emplace_back(); }
  void disable() {}
  void write_byte(uint8_t b) { mock_spi_log().back().push_back(b); }
  uint8_t read_byte() {
    auto &miso = mock_spi_miso();
    if (miso.empty()) return 0x22;
    uint8_t v = miso.front();
    miso.erase(miso.begin());
    return v;
  }
  void write_array(const uint8_t *data, size_t len) {
    mock_spi_log().back().insert(mock_spi_log().back().end(), data, data + len);
  }
  void read_array(uint8_t *out, size_t len) {
    for (size_t i = 0; i < len; ++i) out[i] = read_byte();
  }
};
}  // namespace spi
}  // namespace esphome
