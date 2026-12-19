#pragma once

namespace esphome {
namespace number {
class Number {
 public:
  virtual ~Number() = default;
  void publish_state(float v) {
    state = v;
    has_state_ = true;
    publish_count_++;
  }
  bool has_state() const { return has_state_; }
  void make_call_value(float v) { control(v); }
  void set_internal(bool v) { internal_ = v; }
  bool is_internal() const { return internal_; }
  float state = 0.0f;
  int publish_count_ = 0;

 protected:
  virtual void control(float value) = 0;

 private:
  bool has_state_ = false;
  bool internal_ = false;
};
}  // namespace number
}  // namespace esphome
