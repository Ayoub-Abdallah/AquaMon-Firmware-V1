#include "ModbusRtuMaster.h"
#include "aquamon_modbus_crc.h"

namespace aquamon {

void ModbusRtuMaster::begin() {
  if (dePin_ >= 0) {
    pinMode(static_cast<uint8_t>(dePin_), OUTPUT);
    digitalWrite(static_cast<uint8_t>(dePin_), LOW);  // receive mode by default
  }
}

void ModbusRtuMaster::preTransmit() {
  if (dePin_ >= 0) digitalWrite(static_cast<uint8_t>(dePin_), HIGH);
}

void ModbusRtuMaster::postTransmit() {
  serial_.flush();  // wait for TX to drain before releasing the bus
  if (dePin_ >= 0) digitalWrite(static_cast<uint8_t>(dePin_), LOW);
}

int ModbusRtuMaster::readFrame(uint8_t* buf, int maxLen, uint32_t timeoutMs) {
  const uint32_t start = millis();
  int len = 0;
  uint32_t lastByte = start;
  while ((millis() - start) < timeoutMs) {
    while (serial_.available() > 0) {
      if (len < maxLen) buf[len++] = static_cast<uint8_t>(serial_.read());
      else serial_.read();  // drain overflow
      lastByte = millis();
    }
    // RTU inter-frame gap: ~3.5 char times. 4 ms is safe down to ~9600 baud.
    if (len > 0 && (millis() - lastByte) > 4) break;
  }
  return len;
}

bool ModbusRtuMaster::readRegisters(uint8_t functionCode, uint8_t slave, uint16_t addr,
                                    uint16_t count, uint16_t* out, uint32_t timeoutMs) {
  uint8_t req[8];
  req[0] = slave;
  req[1] = functionCode;
  req[2] = static_cast<uint8_t>(addr >> 8);
  req[3] = static_cast<uint8_t>(addr & 0xFF);
  req[4] = static_cast<uint8_t>(count >> 8);
  req[5] = static_cast<uint8_t>(count & 0xFF);
  const uint16_t crc = modbusCrc16(req, 6);
  req[6] = static_cast<uint8_t>(crc & 0xFF);   // CRC low first
  req[7] = static_cast<uint8_t>(crc >> 8);

  // Clear any stale bytes, then send.
  while (serial_.available() > 0) serial_.read();
  preTransmit();
  serial_.write(req, sizeof(req));
  postTransmit();

  // Expected response: slave, fc, byteCount, data..., crcLo, crcHi
  const int expectedBytes = static_cast<int>(count) * 2;
  uint8_t resp[5 + 64];
  const int got = readFrame(resp, sizeof(resp), timeoutMs);
  if (got < 5) return false;
  if (resp[0] != slave) return false;
  if (resp[1] != functionCode) return false;  // exception responses set the high bit → mismatch
  if (resp[2] != expectedBytes) return false;
  if (got < 3 + expectedBytes + 2) return false;

  const uint16_t respCrc = modbusCrc16(resp, 3 + expectedBytes);
  const uint16_t frameCrc =
      static_cast<uint16_t>(resp[3 + expectedBytes]) |
      (static_cast<uint16_t>(resp[3 + expectedBytes + 1]) << 8);
  if (respCrc != frameCrc) return false;

  for (uint16_t i = 0; i < count; ++i) {
    out[i] = (static_cast<uint16_t>(resp[3 + i * 2]) << 8) | resp[3 + i * 2 + 1];
  }
  return true;
}

bool ModbusRtuMaster::readHoldingRegisters(uint8_t slave, uint16_t addr, uint16_t count,
                                           uint16_t* out, uint32_t timeoutMs) {
  return readRegisters(0x03, slave, addr, count, out, timeoutMs);
}

bool ModbusRtuMaster::readInputRegisters(uint8_t slave, uint16_t addr, uint16_t count,
                                         uint16_t* out, uint32_t timeoutMs) {
  return readRegisters(0x04, slave, addr, count, out, timeoutMs);
}

}  // namespace aquamon
