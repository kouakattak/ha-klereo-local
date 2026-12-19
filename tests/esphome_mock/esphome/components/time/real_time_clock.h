#pragma once
#include <cstdint>

namespace esphome {
struct ESPTime {
  uint8_t second = 0, minute = 0, hour = 0, day_of_week = 1, day_of_month = 1, month = 1;
  uint16_t year = 1970;
  bool is_valid() const { return year >= 2019; }
};
namespace time {
class RealTimeClock {
 public:
  ESPTime now() { return value; }
  ESPTime value;
};
}  // namespace time
}  // namespace esphome
