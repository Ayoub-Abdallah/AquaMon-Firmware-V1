#include "JsnSr04tSensor.h"
#include "aquamon_level_math.h"

namespace aquamon {

// Echo timeout (µs) bounding the max range: 6 m round-trip ≈ 35 ms; allow margin.
static const unsigned long kEchoTimeoutUs = 40000UL;
static const int kMaxSamples = 15;

bool JsnSr04tSensor::begin() {
  pinMode(triggerPin_, OUTPUT);
  pinMode(echoPin_, INPUT);
  digitalWrite(triggerPin_, LOW);
  return true;
}

bool JsnSr04tSensor::readOnceMeters(float& outMeters) {
  // 10 µs trigger pulse.
  digitalWrite(triggerPin_, LOW);
  delayMicroseconds(3);
  digitalWrite(triggerPin_, HIGH);
  delayMicroseconds(10);
  digitalWrite(triggerPin_, LOW);

  const unsigned long echoUs = pulseIn(echoPin_, HIGH, kEchoTimeoutUs);
  if (echoUs == 0) return false;  // timeout / no echo (out of range)

  const float meters = echoMicrosToMeters(static_cast<float>(echoUs), temperatureC_);
  if (meters < minRangeMeters() || meters > maxRangeMeters()) return false;
  outMeters = meters;
  return true;
}

bool JsnSr04tSensor::readDistanceMeters(float& outMeters) {
  int n = samples_;
  if (n < 1) n = 1;
  if (n > kMaxSamples) n = kMaxSamples;

  float buf[kMaxSamples];
  int valid = 0;
  for (int i = 0; i < n; ++i) {
    float m;
    if (readOnceMeters(m)) buf[valid++] = m;
    delay(40);  // JSN-SR04T needs >=~60ms between pings; 40ms + measurement time is safe
  }
  if (valid == 0) return false;

  outMeters = medianFloat(buf, valid);
  return true;
}

}  // namespace aquamon
