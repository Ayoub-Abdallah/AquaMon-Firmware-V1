// Common interface for all AquaMon level sensors. Application code depends only on this, so the
// same firmware runs with any sensor (and any MCU) by swapping the concrete driver. Arduino-free.
#pragma once

namespace aquamon {

class ILevelSensor {
 public:
  virtual ~ILevelSensor() {}

  // One-time setup (pin modes, serial, etc.). Returns false on misconfiguration.
  virtual bool begin() = 0;

  // Measure the distance (meters) from the sensor to the water surface. Returns false on
  // timeout / out-of-range / fault, leaving `outMeters` untouched.
  virtual bool readDistanceMeters(float& outMeters) = 0;

  // Human-readable sensor name for telemetry/diagnostics.
  virtual const char* name() const = 0;

  // Manufacturer min/max sensing range (meters) — lets the app sanity-check geometry.
  virtual float minRangeMeters() const = 0;
  virtual float maxRangeMeters() const = 0;
};

}  // namespace aquamon
