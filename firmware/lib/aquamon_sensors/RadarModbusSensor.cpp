#include "RadarModbusSensor.h"

namespace aquamon {

bool RadarModbusSensor::readDistanceMeters(float& outMeters) {
  uint16_t regs[2] = {0, 0};
  const uint16_t count = config_.registerCount == 2 ? 2 : 1;

  const bool ok = config_.useInputRegisters
                      ? master_.readInputRegisters(config_.slaveId, config_.distanceRegister, count, regs)
                      : master_.readHoldingRegisters(config_.slaveId, config_.distanceRegister, count, regs);
  if (!ok) return false;

  uint32_t raw;
  if (count == 2) {
    raw = config_.highWordFirst
              ? (static_cast<uint32_t>(regs[0]) << 16) | regs[1]
              : (static_cast<uint32_t>(regs[1]) << 16) | regs[0];
  } else {
    raw = regs[0];
  }

  const float meters = static_cast<float>(raw) * config_.scaleToMeters;
  if (meters < 0.0f || meters > maxRangeMeters() * 1.5f) return false;  // implausible → fault
  outMeters = meters;
  return true;
}

}  // namespace aquamon
