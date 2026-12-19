#pragma once

#include <string>

namespace esphome {
namespace update {

struct UpdateInfo {
  std::string latest_version;
  std::string current_version;
  std::string title;
  std::string summary;
  std::string release_url;
  std::string firmware_url;
  std::string md5;
  bool has_progress{false};
  float progress{0};
};

enum UpdateState : uint8_t {
  UPDATE_STATE_UNKNOWN,
  UPDATE_STATE_NO_UPDATE,
  UPDATE_STATE_AVAILABLE,
  UPDATE_STATE_INSTALLING,
};

class UpdateEntity {
 public:
  virtual ~UpdateEntity() = default;
  void publish_state() { published_count_++; }
  void perform() { this->perform(false); }
  virtual void perform(bool force) = 0;
  virtual void check() = 0;

  const UpdateInfo &update_info = update_info_;
  const UpdateState &state = state_;
  int published_count_ = 0;
  void set_internal(bool v) { internal_ = v; }
  bool is_internal() const { return internal_; }

 protected:
  UpdateState state_{UPDATE_STATE_UNKNOWN};
  UpdateInfo update_info_;
  bool internal_ = false;
};

}  // namespace update
}  // namespace esphome
