#pragma once

namespace esphome {
namespace switch_ {
class Switch {
 public:
  virtual ~Switch() = default;
  void publish_state(bool v) {
    state = v;
    has_state_ = true;
    publish_count_++;
  }
  void turn_on() { write_state(true); }
  void turn_off() { write_state(false); }
  void set_internal(bool v) { internal_ = v; }
  bool is_internal() const { return internal_; }
  bool state = false;
  int publish_count_ = 0;

 protected:
  virtual void write_state(bool state) = 0;

 private:
  bool has_state_ = false;
  bool internal_ = false;
};
}  // namespace switch_
}  // namespace esphome
