// AquaMon portable level math — pure, Arduino-free (only <cmath>/<cstdint>), so it compiles and
// runs identically on ESP32, ESP8266, AVR Arduino AND on a host for unit tests. No global state.
#pragma once

#include <cmath>
#include <cstdint>

namespace aquamon {

// Speed of sound in air (m/s) with temperature compensation. Default 20 °C ≈ 343 m/s.
inline float speedOfSoundMps(float temperatureC = 20.0f) {
  return 331.4f + 0.606f * temperatureC;
}

// Ultrasonic echo round-trip time (microseconds) → one-way distance (meters).
inline float echoMicrosToMeters(float echoMicros, float temperatureC = 20.0f) {
  return (echoMicros * 1e-6f * speedOfSoundMps(temperatureC)) * 0.5f;
}

inline float clampf(float v, float lo, float hi) {
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

/**
 * Reservoir level (%) from the measured distance between the sensor (mounted at the top) and the
 * water surface. `emptyDistanceM` is the distance read when the tank is empty (sensor→bottom),
 * `fullDistanceM` the distance read when full (sensor→surface at full). Returns -1 for an invalid
 * geometry (must have emptyDistance > fullDistance).
 */
inline float distanceToLevelPercent(float distanceM, float emptyDistanceM, float fullDistanceM) {
  const float span = emptyDistanceM - fullDistanceM;
  if (span <= 0.0f) return -1.0f;
  return clampf((emptyDistanceM - distanceM) / span * 100.0f, 0.0f, 100.0f);
}

/** Volume (liters) from level % for a known capacity. */
inline float levelPercentToLiters(float levelPercent, float capacityLiters) {
  return clampf(levelPercent, 0.0f, 100.0f) / 100.0f * capacityLiters;
}

/**
 * 4–20 mA current-loop reading → distance (meters) via a linear transfer function. `distAt4mA` and
 * `distAt20mA` come from the transmitter's range configuration (4 mA and 20 mA endpoints). Works
 * for either polarity (4 mA = far or near). Out-of-band currents are clamped to the configured span.
 */
inline float currentToDistance(float milliAmps, float distAt4mA, float distAt20mA) {
  const float t = clampf((milliAmps - 4.0f) / 16.0f, 0.0f, 1.0f);
  return distAt4mA + t * (distAt20mA - distAt4mA);
}

/** True when a 4–20 mA loop reading indicates a sensor/wiring fault (below ~3.6 mA). */
inline bool currentLoopFault(float milliAmps) {
  return milliAmps < 3.6f;
}

/** ADC counts → loop current (mA) across a sense resistor. */
inline float adcToMilliamps(int counts, int adcMaxCounts, float adcVref, float senseOhms) {
  if (adcMaxCounts <= 0 || senseOhms <= 0.0f) return 0.0f;
  const float volts = (static_cast<float>(counts) / static_cast<float>(adcMaxCounts)) * adcVref;
  return volts / senseOhms * 1000.0f;
}

/**
 * Median of up to `kMaxSamples` floats — robust to ultrasonic/radar outliers. Copies into a fixed
 * local buffer (no heap; AVR-safe). Returns NaN for an empty set.
 */
inline float medianFloat(const float* xs, int n) {
  const int kMaxSamples = 31;
  if (n <= 0) return NAN;
  if (n > kMaxSamples) n = kMaxSamples;
  float buf[kMaxSamples];
  for (int i = 0; i < n; ++i) buf[i] = xs[i];
  for (int i = 1; i < n; ++i) { // insertion sort (small n)
    float key = buf[i];
    int j = i - 1;
    while (j >= 0 && buf[j] > key) { buf[j + 1] = buf[j]; --j; }
    buf[j + 1] = key;
  }
  return (n & 1) ? buf[n / 2] : (buf[n / 2 - 1] + buf[n / 2]) * 0.5f;
}

}  // namespace aquamon
