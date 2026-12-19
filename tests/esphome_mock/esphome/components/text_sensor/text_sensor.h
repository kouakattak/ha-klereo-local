#pragma once
#include <string>

namespace esphome {
namespace text_sensor {
class TextSensor {
 public:
  void publish_state(const std::string &v) {
    state = v;
    has_state_ = true;
    publish_count_++;
  }
  bool has_state() const { return has_state_; }
  void set_internal(bool v) { internal_ = v; }
  bool is_internal() const { return internal_; }
  std::string state;
  int publish_count_ = 0;

 private:
  bool has_state_ = false;
  bool internal_ = false;
};
}  // namespace text_sensor
}  // namespace esphome
