#pragma once

namespace esphome {
namespace button {
class Button {
 public:
  virtual ~Button() = default;
  void press() { press_action(); }
  void set_internal(bool v) { internal_ = v; }
  bool is_internal() const { return internal_; }

 protected:
  virtual void press_action() = 0;

 private:
  bool internal_ = false;
};
}  // namespace button
}  // namespace esphome
