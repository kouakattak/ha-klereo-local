#pragma once

namespace esphome {
namespace binary_sensor {
class BinarySensor {
 public:
  void publish_state(bool v) {
    state = v;
    has_state_ = true;
    publish_count_++;
  }
  void invalidate_state() { has_state_ = false; }
  bool has_state() const { return has_state_; }
  void set_internal(bool v) { internal_ = v; }
  bool is_internal() const { return internal_; }
  bool state = false;
  int publish_count_ = 0;

 private:
  bool has_state_ = false;
  bool internal_ = false;
};
}  // namespace binary_sensor
}  // namespace esphome
