#pragma once
#include <string>

namespace esphome {
namespace select {
class Select {
 public:
  virtual ~Select() = default;
  void publish_state(const std::string &v) {
    state = v;
    has_state_ = true;
    publish_count_++;
  }
  void publish_state(const char *v) { publish_state(std::string(v ? v : "")); }
  bool has_state() const { return has_state_; }
  const std::string &current_option() const { return state; }
  void make_call_option(const std::string &v) { control(v); }
  void set_internal(bool v) { internal_ = v; }
  bool is_internal() const { return internal_; }
  std::string state;
  int publish_count_ = 0;

 protected:
  virtual void control(const std::string &value) = 0;

 private:
  bool has_state_ = false;
  bool internal_ = false;
};
}  // namespace select
}  // namespace esphome
