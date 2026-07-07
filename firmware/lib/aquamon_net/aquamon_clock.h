// Wall-clock reconstruction for store-and-forward telemetry. Arduino-free / host-tested.
//
// Two problems this solves:
//  1. `millis()` is a 32-bit counter that wraps to 0 about every 49.7 days. MonotonicClock folds it
//     into a 64-bit value so timestamps stay ordered across a wrap (call tick() often enough that no
//     full wrap is missed between calls — the edge loop runs every few seconds, so this holds).
//  2. A controller with no WiFi has no real clock. We stamp every sample with the monotonic value at
//     capture, and once NTP is obtained record the offset (realEpochMs - monotonicMs). Any buffered
//     sample's true epoch is then `monoMs + offset`, so back-fill after an outage carries the real
//     measurement times — not the (much later) reconnect time.
#pragma once

#include <cstdint>

namespace aquamon {

class MonotonicClock {
 public:
  // Feed the raw 32-bit millis() reading; returns the folded 64-bit monotonic ms.
  uint64_t tick(uint32_t millisNow) {
    if (millisNow < last_) high_ += 0x100000000ULL;  // a wrap happened since the last call
    last_ = millisNow;
    return high_ + millisNow;
  }

  uint64_t now() const { return high_ + last_; }

 private:
  uint64_t high_ = 0;
  uint32_t last_ = 0;
};

// Maps the monotonic timeline onto wall-clock epoch ms once a real time source is available.
class EpochMapper {
 public:
  bool synced() const { return synced_; }

  // Anchor the mapping: `epochMs` is "now" in real time, `monoMs` is the monotonic value at the same
  // instant. Re-callable (e.g. periodic NTP resync) to correct slow RTC/crystal drift.
  void sync(uint64_t epochMs, uint64_t monoMs) {
    offset_ = static_cast<int64_t>(epochMs) - static_cast<int64_t>(monoMs);
    synced_ = true;
  }

  // Reconstruct the wall-clock epoch ms for a sample captured at monotonic `monoMs`.
  uint64_t toEpochMs(uint64_t monoMs) const {
    return static_cast<uint64_t>(static_cast<int64_t>(monoMs) + offset_);
  }

  int64_t offsetMs() const { return offset_; }

 private:
  int64_t offset_ = 0;
  bool synced_ = false;
};

}  // namespace aquamon
