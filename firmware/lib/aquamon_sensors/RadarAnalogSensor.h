// 80 GHz FMCW radar level transmitter read via its 4–20 mA current loop (across a sense resistor
// on an ADC pin). For reservoirs over ~6 m, harsh media, vapours, etc. Portable across MCUs — ADC
// resolution/Vref are configured per board (sensible defaults selected at compile time).
#pragma once

#include <Arduino.h>
#include "ILevelSensor.h"

namespace aquamon {

#if defined(ESP32)
inline constexpr int kDefaultAdcMaxCounts = 4095;     // 12-bit
inline constexpr float kDefaultAdcVref = 3.3f;
#elif defined(ESP8266)
inline constexpr int kDefaultAdcMaxCounts = 1023;     // 10-bit A0 (NodeMCU has an onboard divider to ~3.3V)
inline constexpr float kDefaultAdcVref = 3.3f;
#else
inline constexpr int kDefaultAdcMaxCounts = 1023;     // classic AVR 10-bit
inline constexpr float kDefaultAdcVref = 5.0f;
#endif

class RadarAnalogSensor : public ILevelSensor {
 public:
  // distAt4mA / distAt20mA define the transmitter's range mapping (often distance-mode: far @ 4 mA).
  // senseOhms: the current-sense resistor (e.g. 150 Ω → 0.6–3.0 V for a 3.3 V ADC).
  RadarAnalogSensor(uint8_t adcPin, float senseOhms, float distAt4mA, float distAt20mA,
                    uint8_t samples = 8, int adcMaxCounts = kDefaultAdcMaxCounts,
                    float adcVref = kDefaultAdcVref)
      : adcPin_(adcPin),
        senseOhms_(senseOhms),
        distAt4mA_(distAt4mA),
        distAt20mA_(distAt20mA),
        samples_(samples),
        adcMaxCounts_(adcMaxCounts),
        adcVref_(adcVref) {}

  bool begin() override;
  bool readDistanceMeters(float& outMeters) override;
  bool readMilliamps(float& outMilliamps);

  const char* name() const override { return "80GHz-Radar(4-20mA)"; }
  float minRangeMeters() const override { return distAt4mA_ < distAt20mA_ ? distAt4mA_ : distAt20mA_; }
  float maxRangeMeters() const override { return distAt4mA_ > distAt20mA_ ? distAt4mA_ : distAt20mA_; }

 private:
  uint8_t adcPin_;
  float senseOhms_;
  float distAt4mA_;
  float distAt20mA_;
  uint8_t samples_;
  int adcMaxCounts_;
  float adcVref_;
};

}  // namespace aquamon
