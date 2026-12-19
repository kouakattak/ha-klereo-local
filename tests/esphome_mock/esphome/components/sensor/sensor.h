#pragma once

namespace esphome {
namespace sensor {
class Sensor {
 public:
  void publish_state(float v) {
    state = v;
    has_state_ = true;
    publish_count_++;
  }
  bool has_state() const { return has_state_; }
  void set_internal(bool v) { internal_ = v; }
  bool is_internal() const { return internal_; }
  float state = 0.0f;
  int publish_count_ = 0;

 private:
  bool has_state_ = false;
  bool internal_ = false;
};
}  // namespace sensor
}  // namespace esphome
