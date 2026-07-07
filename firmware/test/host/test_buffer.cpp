// Host unit tests for AquaMon's offline store-and-forward (no Arduino — plain g++).
//   g++ -std=c++17 -I firmware/lib/aquamon_net firmware/test/host/test_buffer.cpp -o /tmp/tb && /tmp/tb
#include <cstdio>
#include <cstdint>
#include "aquamon_buffer.h"
#include "aquamon_clock.h"

static int failures = 0;
#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);              \
      ++failures;                                                              \
    }                                                                          \
  } while (0)

static aquamon::Sample mk(uint64_t t) {
  aquamon::Sample s;
  s.monoMs = t;
  s.distanceMm = (float)t;
  s.levelPercent = (float)(t % 100);
  return s;
}

int main() {
  using namespace aquamon;

  // ── Ring buffer: basic FIFO ────────────────────────────────────────────────
  {
    SampleRingBuffer<4> b;
    CHECK(b.empty() && b.size() == 0 && b.capacity() == 4);
    b.push(mk(10));
    b.push(mk(20));
    CHECK(b.size() == 2 && !b.full());
    Sample s;
    CHECK(b.peek(0, s) && s.monoMs == 10);  // oldest first
    CHECK(b.peek(1, s) && s.monoMs == 20);
    CHECK(!b.peek(2, s));                    // out of range
    b.popFront(1);
    CHECK(b.size() == 1);
    CHECK(b.peek(0, s) && s.monoMs == 20);
  }

  // ── Ring buffer: overwrite-oldest on overflow, with drop accounting ─────────
  {
    SampleRingBuffer<3> b;
    b.push(mk(1));
    b.push(mk(2));
    b.push(mk(3));
    CHECK(b.full() && b.dropped() == 0);
    b.push(mk(4));  // evicts 1
    b.push(mk(5));  // evicts 2
    CHECK(b.size() == 3 && b.dropped() == 2);
    Sample s;
    CHECK(b.peek(0, s) && s.monoMs == 3);  // newest data retained, oldest dropped
    CHECK(b.peek(2, s) && s.monoMs == 5);
  }

  // ── popFront clamps; clear resets ──────────────────────────────────────────
  {
    SampleRingBuffer<4> b;
    b.push(mk(1));
    b.push(mk(2));
    b.popFront(10);  // more than present
    CHECK(b.empty());
    b.push(mk(7));
    b.clear();
    CHECK(b.empty());
  }

  // ── MonotonicClock: folds a 32-bit millis() wrap into a rising 64-bit value ─
  {
    MonotonicClock c;
    CHECK(c.tick(0) == 0);
    CHECK(c.tick(1000) == 1000);
    CHECK(c.tick(0xFFFFFFFFu) == 0xFFFFFFFFull);
    // wrap: next reading is small again, but the 64-bit value keeps rising
    CHECK(c.tick(5) == 0x100000005ull);
    CHECK(c.now() == 0x100000005ull);
  }

  // ── EpochMapper: reconstructs real measurement time for buffered samples ────
  {
    EpochMapper m;
    CHECK(!m.synced());
    // At mono=60000ms the real time is 1_700_000_000_000ms.
    m.sync(1700000000000ull, 60000ull);
    CHECK(m.synced());
    // A sample captured 10s earlier (mono=50000) must map 10s before the anchor.
    CHECK(m.toEpochMs(50000ull) == 1699999990000ull);
    CHECK(m.toEpochMs(60000ull) == 1700000000000ull);
  }

  if (failures == 0) std::printf("OK — all firmware store-and-forward tests passed\n");
  return failures == 0 ? 0 : 1;
}
