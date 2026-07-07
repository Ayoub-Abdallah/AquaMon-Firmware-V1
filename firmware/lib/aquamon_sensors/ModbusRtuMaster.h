// Minimal portable Modbus RTU master over any Arduino Stream (HardwareSerial / SoftwareSerial),
// with optional DE/RE pin for a half-duplex RS485 transceiver (e.g. MAX485). Used to read 80 GHz
// radar level transmitters that expose RS485 Modbus. Portable across ESP32/ESP8266/AVR.
#pragma once

#include <Arduino.h>

namespace aquamon {

class ModbusRtuMaster {
 public:
  // dePin: GPIO driving the RS485 transceiver's DE/RE (HIGH=transmit). -1 if the transceiver
  // auto-directions (or for plain UART). baudUs is the per-character time used for inter-frame gaps.
  ModbusRtuMaster(Stream& serial, int dePin = -1) : serial_(serial), dePin_(dePin) {}

  void begin();

  // Read `count` 16-bit holding registers (FC=0x03) starting at `addr`. Returns false on
  // timeout / CRC error / exception. `out` must hold `count` words.
  bool readHoldingRegisters(uint8_t slave, uint16_t addr, uint16_t count, uint16_t* out,
                            uint32_t timeoutMs = 300);

  // Read `count` 16-bit input registers (FC=0x04).
  bool readInputRegisters(uint8_t slave, uint16_t addr, uint16_t count, uint16_t* out,
                          uint32_t timeoutMs = 300);

 private:
  bool readRegisters(uint8_t functionCode, uint8_t slave, uint16_t addr, uint16_t count,
                     uint16_t* out, uint32_t timeoutMs);
  void preTransmit();
  void postTransmit();
  int readFrame(uint8_t* buf, int maxLen, uint32_t timeoutMs);

  Stream& serial_;
  int dePin_;
};

}  // namespace aquamon
