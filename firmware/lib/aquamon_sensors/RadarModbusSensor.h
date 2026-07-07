// 80 GHz FMCW radar level transmitter read over RS485 Modbus RTU (e.g. AS-800CD / Optiwave 3500
// generation). Reads the distance register(s) and scales to meters. Supports a single 16-bit
// register or a 32-bit value across two registers (word order configurable). Portable across MCUs.
#pragma once

#include <Arduino.h>
#include "ILevelSensor.h"
#include "ModbusRtuMaster.h"

namespace aquamon {

struct RadarModbusConfig {
  uint8_t slaveId = 1;
  uint16_t distanceRegister = 0;     // holding/input register holding the distance
  uint16_t registerCount = 1;        // 1 (16-bit) or 2 (32-bit)
  bool useInputRegisters = false;    // false = holding (FC03), true = input (FC04)
  bool highWordFirst = true;         // for 32-bit values
  float scaleToMeters = 0.001f;      // e.g. register in mm → 0.001
  float maxRange = 30.0f;            // for sanity checks / reporting
};

class RadarModbusSensor : public ILevelSensor {
 public:
  RadarModbusSensor(ModbusRtuMaster& master, const RadarModbusConfig& config)
      : master_(master), config_(config) {}

  bool begin() override { return config_.registerCount == 1 || config_.registerCount == 2; }
  bool readDistanceMeters(float& outMeters) override;

  const char* name() const override { return "80GHz-Radar(Modbus)"; }
  float minRangeMeters() const override { return 0.1f; }
  float maxRangeMeters() const override { return config_.maxRange; }

 private:
  ModbusRtuMaster& master_;
  RadarModbusConfig config_;
};

}  // namespace aquamon
