#pragma once
#include <cstdint>

namespace esphome {
inline uint32_t &mock_millis_ref() {
  static uint32_t t = 1000;
  return t;
}
inline uint32_t millis() { return mock_millis_ref(); }
inline void set_mock_millis(uint32_t ms) { mock_millis_ref() = ms; }
inline void advance_mock_millis(uint32_t delta_ms) { mock_millis_ref() += delta_ms; }
inline void delay(uint32_t ms) { advance_mock_millis(ms); }
inline void delayMicroseconds(uint32_t) {}
}  // namespace esphome
