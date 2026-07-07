// JSN-SR04T waterproof ultrasonic range finder (trigger/echo "Mode 1"). For reservoirs up to ~6 m.
// Portable: uses only Arduino core (pinMode/digitalWrite/delayMicroseconds/pulseIn/micros), so the
// same code runs on ESP32, ESP8266 and AVR Arduino.
#pragma once

#include <Arduino.h>
#include "ILevelSensor.h"

namespace aquamon {

class JsnSr04tSensor : public ILevelSensor {
 public:
  // samples are taken per read and median-filtered (robust to surface ripple / spurious echoes).
  JsnSr04tSensor(uint8_t triggerPin, uint8_t echoPin, uint8_t samples = 5)
      : triggerPin_(triggerPin), echoPin_(echoPin), samples_(samples) {}

  bool begin() override;
  bool readDistanceMeters(float& outMeters) override;

  const char* name() const override { return "JSN-SR04T"; }
  float minRangeMeters() const override { return 0.25f; }
  float maxRangeMeters() const override { return 6.0f; }

  void setTemperatureC(float c) { temperatureC_ = c; }  // speed-of-sound compensation

 private:
  bool readOnceMeters(float& outMeters);

  uint8_t triggerPin_;
  uint8_t echoPin_;
  uint8_t samples_;
  float temperatureC_ = 20.0f;
};

}  // namespace aquamon
