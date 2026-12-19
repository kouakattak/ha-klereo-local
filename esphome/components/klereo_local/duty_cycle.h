#pragma once

#include <cstdint>

namespace esphome {
namespace klereo_local {

// Airtime of one transmission: preamble (4 B) + sync word (4 B) + payload at 15625 sym/s, rounded up.
inline uint32_t klink_airtime_ms(uint32_t raw_len) { return ((raw_len + 8u) * 8u * 1000u + 15624u) / 15625u; }

// Sliding one-hour transmit budget for the 868.0-868.6 MHz band (EN 300 220: 1 % duty cycle = 36 s per hour).
class DutyCycleLimiter {
 public:
  static constexpr uint32_t HOURLY_LIMIT_MS = 36000u;
  // Autonomous polling may only use 75 % of the budget: the rest is kept for user commands.
  static constexpr uint32_t BACKGROUND_LIMIT_MS = 27000u;

  bool allows(uint32_t now_ms, uint32_t airtime_ms, bool background) {
    return used_ms(now_ms) + airtime_ms <= (background ? BACKGROUND_LIMIT_MS : HOURLY_LIMIT_MS);
  }
  void add(uint32_t now_ms, uint32_t airtime_ms) {
    roll(now_ms);
    buckets_[head_] = static_cast<uint16_t>(buckets_[head_] + airtime_ms);
    total_ += airtime_ms;
  }
  uint32_t used_ms(uint32_t now_ms) {
    roll(now_ms);
    return total_;
  }

 private:
  static constexpr uint32_t BUCKET_MS = 60000u;
  static constexpr uint32_t BUCKETS = 61u;  // 60 full minutes + the current one: never underestimates the last hour

  void roll(uint32_t now_ms) {
    if (!started_) {
      started_ = true;
      bucket_start_ = now_ms;
    }
    uint32_t steps = (now_ms - bucket_start_) / BUCKET_MS;  // Wrap-safe
    bucket_start_ += steps * BUCKET_MS;
    if (steps > BUCKETS) steps = BUCKETS;
    for (; steps > 0; --steps) {
      head_ = (head_ + 1u) % BUCKETS;
      total_ -= buckets_[head_];
      buckets_[head_] = 0;
    }
  }

  uint16_t buckets_[BUCKETS] = {};
  uint32_t head_ = 0;
  uint32_t total_ = 0;
  uint32_t bucket_start_ = 0;
  bool started_ = false;
};

}  // namespace klereo_local
}  // namespace esphome
