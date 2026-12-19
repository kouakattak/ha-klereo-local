#pragma once
#include <string>

namespace esphome {
namespace event {
class Event {
 public:
  void trigger(const char *event_type) {
    last_event = event_type ? event_type : "";
    trigger_count_++;
  }
  void trigger(const std::string &event_type) { trigger(event_type.c_str()); }
  void set_internal(bool v) { internal_ = v; }
  bool is_internal() const { return internal_; }
  std::string last_event;
  int trigger_count_ = 0;

 private:
  bool internal_ = false;
};
}  // namespace event
}  // namespace esphome
