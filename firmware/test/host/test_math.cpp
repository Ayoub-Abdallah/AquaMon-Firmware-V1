// Host unit tests for AquaMon's portable sensor math (no Arduino — plain g++).
//   g++ -std=c++17 -I firmware/lib/aquamon_sensors firmware/test/host/test_math.cpp -o /tmp/t && /tmp/t
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include "aquamon_level_math.h"
#include "aquamon_modbus_crc.h"

static int failures = 0;
#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);              \
      ++failures;                                                              \
    }                                                                          \
  } while (0)
static bool near(float a, float b, float eps = 0.01f) { return std::fabs(a - b) <= eps; }

int main() {
  using namespace aquamon;

  // distanceToLevelPercent: sensor at top, empty=3.0m, full=0.3m
  CHECK(near(distanceToLevelPercent(0.3f, 3.0f, 0.3f), 100.0f));
  CHECK(near(distanceToLevelPercent(3.0f, 3.0f, 0.3f), 0.0f));
  CHECK(near(distanceToLevelPercent(1.65f, 3.0f, 0.3f), 50.0f));
  CHECK(near(distanceToLevelPercent(5.0f, 3.0f, 0.3f), 0.0f)); // clamped
  CHECK(distanceToLevelPercent(1.0f, 0.3f, 3.0f) < 0.0f);      // invalid geometry

  // volume
  CHECK(near(levelPercentToLiters(50.0f, 100000.0f), 50000.0f, 1.0f));

  // 4-20 mA → distance (radar configured 0 m @ 20 mA, 30 m @ 4 mA — typical "distance" mode)
  CHECK(near(currentToDistance(4.0f, 30.0f, 0.0f), 30.0f));
  CHECK(near(currentToDistance(20.0f, 30.0f, 0.0f), 0.0f));
  CHECK(near(currentToDistance(12.0f, 30.0f, 0.0f), 15.0f));
  CHECK(currentLoopFault(3.0f));
  CHECK(!currentLoopFault(4.0f));

  // ADC → mA: 12-bit (4095) @ 3.3 Vref, 150 Ω sense; 20 mA → 3.0 V → 3722 counts
  CHECK(near(adcToMilliamps(3722, 4095, 3.3f, 150.0f), 20.0f, 0.1f));
  CHECK(near(adcToMilliamps(744, 4095, 3.3f, 150.0f), 4.0f, 0.1f)); // 4 mA → 0.6 V

  // ultrasonic echo: 343 m/s @ 20 °C, 1000 µs round trip → 0.1715 m one-way
  CHECK(near(echoMicrosToMeters(1000.0f, 20.0f), 0.1715f, 0.001f));

  // median is robust to a single outlier
  float a[] = {1.0f, 1.02f, 0.98f, 50.0f, 1.01f};
  CHECK(near(medianFloat(a, 5), 1.01f, 0.001f));
  float b[] = {4.0f, 1.0f, 2.0f, 3.0f};
  CHECK(near(medianFloat(b, 4), 2.5f, 0.001f));

  // Modbus CRC-16 standard check value: CRC("123456789") == 0x4B37
  CHECK(modbusCrc16(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0x4B37);

  if (failures == 0) std::printf("OK — all firmware math tests passed\n");
  return failures == 0 ? 0 : 1;
}
