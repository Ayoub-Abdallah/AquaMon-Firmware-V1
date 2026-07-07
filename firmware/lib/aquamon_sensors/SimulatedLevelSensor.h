// Simulated level sensor — hardware-free demo driver (-DAQUAMON_SENSOR_SIM).
//
// Lets the FULL production firmware run on a bare MCU (e.g. an ESP8266 + a small motor and no
// sensors): instead of echo timing, the "water level" comes from a tiny physics model driven by
// the pump relay — level RISES while the pump runs, DRAINS from consumption otherwise, with a
// little measurement noise so the dashboard chart looks alive. The value is converted back to a
// distance-to-surface reading, so every downstream stage (level math, ring buffer, back-fill,
// thresholds, autonomous pump regulation) is exercised exactly as with a real sensor.
#pragma once

#include <Arduino.h>

#include "ILevelSensor.h"

namespace aquamon {

class SimulatedLevelSensor : public ILevelSensor {
 public:
  /** Geometry must match AQUAMON_EMPTY/FULL_DISTANCE_M so % round-trips exactly. */
  SimulatedLevelSensor(float emptyDistanceM, float fullDistanceM,
                       float startLevelPercent = 55.0f,
                       float fillPerSamplePct = 2.2f,
                       float drainPerSamplePct = 0.6f)
      : emptyM_(emptyDistanceM),
        fullM_(fullDistanceM),
        levelPct_(startLevelPercent),
        fillPct_(fillPerSamplePct),
        drainPct_(drainPerSamplePct) {}

  /** Called by the app loop so the simulation reacts to the (real!) relay state. */
  void setPumpState(bool on) { pumpOn_ = on; }

  /** Keep the sim's distance↔% mapping in step with geometry pushed from the cloud. */
  void setGeometry(float emptyDistanceM, float fullDistanceM) {
    emptyM_ = emptyDistanceM;
    fullM_ = fullDistanceM;
  }

  bool begin() override {
    randomSeed(micros());
    return true;
  }

  bool readDistanceMeters(float& outMeters) override {
    // Physics step: the pump fills, consumption drains.
    levelPct_ += pumpOn_ ? fillPct_ : -drainPct_;
    // Sensor noise (±0.4 %) so the live chart wiggles like a real measurement.
    levelPct_ += (random(-40, 41)) / 100.0f;
    levelPct_ = constrain(levelPct_, 2.0f, 100.0f);

    // Convert back to what a physical sensor reports: distance to the surface.
    outMeters = emptyM_ - (levelPct_ / 100.0f) * (emptyM_ - fullM_);
    return true;
  }

  const char* name() const override { return "Simulated level (demo — no sensor attached)"; }
  float minRangeMeters() const override { return fullM_; }
  float maxRangeMeters() const override { return emptyM_; }

 private:
  float emptyM_;
  float fullM_;
  float levelPct_;
  float fillPct_;
  float drainPct_;
  bool pumpOn_ = false;
};

}  // namespace aquamon
