// Offline store-and-forward ring buffer for AquaMon edge controllers.
//
// When the uplink (WiFi/MQTT) is down the controller keeps sampling and parks each reading here,
// in RAM, so no measurement is lost during an outage. The newest data is always kept: once the
// buffer is full the OLDEST sample is overwritten (and counted as dropped) rather than refusing new
// ones — a long outage degrades to "last N samples + a dropped count" instead of going blind.
//
// Samples store a 64-bit MONOTONIC timestamp (see monoMs), not wall-clock epoch: a device with no
// WiFi has no real clock yet. At back-fill time, once NTP has been obtained, each sample's true
// epoch is reconstructed as `monoMs + epochOffsetMs`. This is why a controller that boots with no
// network can still record correctly-timed history and replay it the moment it first connects.
//
// Arduino-free (only <cstdint>/<cstddef>) so the exact code that runs on the MCU is unit-tested on
// the host — see firmware/test/host/test_buffer.cpp.
#pragma once

#include <cstddef>
#include <cstdint>

namespace aquamon {

// One buffered measurement. `monoMs` is a wrap-safe 64-bit monotonic clock (ms since boot); the
// level values are the same physical reading expressed two ways, matching the telemetry contract.
// `pumpOn` snapshots the relay state at sample time, so pump history back-fills correctly after an
// outage (the pump keeps regulating autonomously while offline).
struct Sample {
  uint64_t monoMs = 0;
  float distanceMm = 0.0f;
  float levelPercent = 0.0f;
  bool pumpOn = false;
};

// Fixed-capacity FIFO with overwrite-oldest semantics. Statically sized (no heap) so memory use is
// known at build time. Not thread-safe — the edge loop is single-threaded.
template <std::size_t Capacity>
class SampleRingBuffer {
  static_assert(Capacity > 0, "buffer capacity must be > 0");

 public:
  std::size_t size() const { return count_; }
  std::size_t capacity() const { return Capacity; }
  bool empty() const { return count_ == 0; }
  bool full() const { return count_ == Capacity; }

  // Total samples discarded because the buffer was full when a new one arrived. Surfaced in the
  // status heartbeat so an operator can see when an outage outlasted local storage.
  uint32_t dropped() const { return dropped_; }

  // Append the newest sample. Overwrites (and counts) the oldest if at capacity.
  void push(const Sample& s) {
    if (count_ == Capacity) {
      head_ = advance(head_);  // evict oldest
      ++dropped_;
    } else {
      ++count_;
    }
    buf_[tail_] = s;
    tail_ = advance(tail_);
  }

  // Read the i-th oldest sample (0 == oldest) without removing it. False if out of range.
  bool peek(std::size_t i, Sample& out) const {
    if (i >= count_) return false;
    out = buf_[(head_ + i) % Capacity];
    return true;
  }

  // Drop the n oldest samples (call after they have been acknowledged/published). Clamped to size.
  void popFront(std::size_t n) {
    if (n > count_) n = count_;
    head_ = (head_ + n) % Capacity;
    count_ -= n;
  }

  void clear() {
    head_ = tail_ = count_ = 0;
  }

 private:
  static std::size_t advance(std::size_t i) { return (i + 1) % Capacity; }

  Sample buf_[Capacity];
  std::size_t head_ = 0;   // index of oldest
  std::size_t tail_ = 0;   // next write slot
  std::size_t count_ = 0;
  uint32_t dropped_ = 0;
};

}  // namespace aquamon
