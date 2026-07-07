#include "RadarAnalogSensor.h"
#include "aquamon_level_math.h"

namespace aquamon {

bool RadarAnalogSensor::begin() {
#if !defined(ESP8266)
  pinMode(adcPin_, INPUT);  // ESP8266's A0 is a dedicated pin; pinMode is a no-op/unsupported
#endif
  return senseOhms_ > 0.0f && adcMaxCounts_ > 0;
}

bool RadarAnalogSensor::readMilliamps(float& outMilliamps) {
  int n = samples_ < 1 ? 1 : samples_;
  long acc = 0;
  for (int i = 0; i < n; ++i) {
    acc += analogRead(adcPin_);
    delay(2);
  }
  const int avgCounts = static_cast<int>(acc / n);
  outMilliamps = adcToMilliamps(avgCounts, adcMaxCounts_, adcVref_, senseOhms_);
  return true;
}

bool RadarAnalogSensor::readDistanceMeters(float& outMeters) {
  float mA;
  if (!readMilliamps(mA)) return false;
  if (currentLoopFault(mA)) return false;  // < 3.6 mA → broken loop / sensor fault
  outMeters = currentToDistance(mA, distAt4mA_, distAt20mA_);
  return true;
}

}  // namespace aquamon
