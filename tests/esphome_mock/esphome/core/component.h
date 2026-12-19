#pragma once

namespace esphome {
namespace setup_priority {
static constexpr float DATA = 600.0f;
static constexpr float AFTER_WIFI = 250.0f;
static constexpr float LATE = -100.0f;
}

class Component {
 public:
  virtual ~Component() = default;
  virtual void setup() {}
  virtual void loop() {}
  virtual void dump_config() {}
  virtual float get_setup_priority() const { return 0.0f; }
  void mark_failed() { failed_ = true; }
  bool is_failed() const { return failed_; }

 private:
  bool failed_ = false;
};

class PollingComponent : public Component {
 public:
  virtual void update() {}
};
}  // namespace esphome
