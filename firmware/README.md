# AquaMon firmware

ESP32 / ESP8266 / AVR edge controller (PlatformIO + Arduino). The device ⇄ cloud contract is
mirrored from `packages/shared-types` in [`include/contract.h`](include/contract.h).

## Portable sensor drivers — [`lib/aquamon_sensors`](lib/aquamon_sensors)

The **same application code runs on any supported MCU**; only Arduino-core APIs are used. Two
production sensors are supported, selected by a build flag:

| Sensor | Range | Interface | Driver |
|---|---|---|---|
| **JSN-SR04T** waterproof ultrasonic | up to ~6 m | trigger/echo | `JsnSr04tSensor` *(default)* |
| **80 GHz FMCW radar** (AS-800CD / Optiwave 3500 class) | > 6 m, harsh media | **4–20 mA** | `RadarAnalogSensor` (`-DAQUAMON_SENSOR_RADAR_ANALOG`) |
| **80 GHz FMCW radar** | > 6 m | **RS485 Modbus RTU** | `RadarModbusSensor` (`-DAQUAMON_SENSOR_RADAR_MODBUS`) |
| **Simulated level** — demo, no hardware | — | pump-driven physics model | `SimulatedLevelSensor` (`-DAQUAMON_SENSOR_SIM`) — see [DEMO-ESP8266.md](DEMO-ESP8266.md) |

All drivers implement [`ILevelSensor`](lib/aquamon_sensors/ILevelSensor.h) (`readDistanceMeters`),
so the app is sensor-agnostic. The error-prone math (level %, mA→distance, ADC→mA, ultrasonic
echo, median filtering, Modbus CRC-16) lives in Arduino-free headers
([`aquamon_level_math.h`](lib/aquamon_sensors/aquamon_level_math.h),
[`aquamon_modbus_crc.h`](lib/aquamon_sensors/aquamon_modbus_crc.h)) and is unit-tested on the host.

### Build & flash

```bash
cd firmware
pio run                              # default: ESP32 WROVER + JSN-SR04T
pio run -e esp32dev                  # generic ESP32
pio run -e nodemcuv2                 # ESP8266 (same code, different MCU)
pio run -e esp8266-demo              # ESP8266 DEMO: no sensors, simulated level + real motor
pio run -e esp32dev-radar-analog     # 80 GHz radar via 4–20 mA
pio run -e esp32dev-radar-modbus     # 80 GHz radar via RS485 Modbus
pio run -t upload && pio device monitor
```

> **No sensors? Full walkthrough:** [DEMO-ESP8266.md](DEMO-ESP8266.md) runs the complete platform
> demo (sync, thresholds, autonomous pump on a real motor, live dashboard chart) on a bare ESP8266.

Wiring, pins, reservoir geometry and the radar range mapping are configured via build flags
(`AQUAMON_JSN_TRIG_PIN`, `AQUAMON_RADAR_ADC_PIN`, `AQUAMON_RADAR_SENSE_OHMS`,
`AQUAMON_RADAR_DIST_AT_4MA/20MA`, `AQUAMON_EMPTY_DISTANCE_M`, `AQUAMON_FULL_DISTANCE_M`, …) or a
local `secrets.h` ([config.example.h](include/config.example.h)).

## Store-and-forward (offline resilience) — [`lib/aquamon_net`](lib/aquamon_net)

Sampling is decoupled from connectivity, so an outage never loses data:

1. **Always sampling.** Every `AQUAMON_SAMPLE_INTERVAL_MS` the sensor is read and parked in a RAM
   ring buffer ([`aquamon_buffer.h`](lib/aquamon_net/aquamon_buffer.h)) — link up or down, even from a
   cold boot that has never seen WiFi. When the buffer fills, the **oldest** sample is overwritten
   (and counted) so the newest history is always kept.
2. **Correct timestamps without a clock.** A device with no WiFi has no real time. Each sample is
   stamped with a wrap-safe 64-bit monotonic clock; once NTP is obtained the offset
   (`realEpoch − monotonic`) is recorded and every buffered sample's true epoch is reconstructed at
   flush ([`aquamon_clock.h`](lib/aquamon_net/aquamon_clock.h)). Back-filled history therefore carries
   its **real measurement times**, not the (later) reconnect time.
3. **Reconnect lifecycle.** On (re)connect the device publishes a **retained `status`** (online,
   firmware, RSSI, uptime, `bufferedReadings`) — refreshing its details in the app — then emits a
   `power_restored` **event** declaring the gap, and **back-fills** the buffer in batches
   (`AQUAMON_BACKFILL_BATCH` samples per publish). A **Last Will** retained `status{online:false}`
   lets the broker flip the device offline instantly on an unclean drop. Replayed readings are tagged
   `quality:"stale"`.

Back-fill is **idempotent** end-to-end: the broker delivers at QoS 1 and the backend upserts on
`(device_id, sensor_id, metric, time)` `ON CONFLICT DO NOTHING`, so a redelivered or re-flushed batch
never double-counts.

Networking is enabled by copying [`config.example.h`](include/config.example.h) → `secrets.h` (set
`WIFI_SSID`). **Without `secrets.h` the firmware still builds and runs**, draining the same buffer to
serial — so `pio run` works on a bare checkout. Tuning knobs (`AQUAMON_BUFFER_CAPACITY`,
`AQUAMON_REPORT_INTERVAL_MS`, `AQUAMON_BACKFILL_BATCH`, …) are documented in `config.example.h`.

## On-device technician portal — [`lib/aquamon_net/DevicePortal.h`](lib/aquamon_net/DevicePortal.h)

The controller serves its own **password-protected status page** over HTTP, so an AquaMon technician
on the local network can confirm — at the device, in real time — which unit this is and that it is
healthy, without any cloud round-trip:

- **Restricted to staff.** HTTP Basic Auth (`PORTAL_USER` / `PORTAL_PASS` in `secrets.h`, *not* the
  tenant app login). Both the page and its `/api/status` JSON are auth-gated.
- **Shows** the serial number, the cloud device ID + bound reservoir, sensor type and firmware,
  connectivity (SSID / IP / RSSI / uptime / free heap) and the store-and-forward buffer depth.
- **Live.** The page polls `/api/status` every ~2.5 s and updates the tank fill, level, link state.

The markup lives once in `DevicePortal.h` (PROGMEM); [`portal/preview.html`](portal/preview.html) is
the same file extracted for design preview (opened from disk it falls back to mock data; served by the
device it polls the real endpoint). Browse to `http://<device-ip>/` after the device joins Wi-Fi.

### Host unit tests (no hardware needed)

```bash
g++ -std=c++17 -I lib/aquamon_sensors test/host/test_math.cpp   -o /tmp/t  && /tmp/t   # sensor math
g++ -std=c++17 -I lib/aquamon_net     test/host/test_buffer.cpp -o /tmp/tb && /tmp/tb  # store-and-forward
```

## Status

Reads a real sensor through the portable library and reports `TelemetryPayload` (matching the shared
zod schema) over **WiFi + MQTT** with retained `status` + Last Will, NTP-accurate timestamps, and a
RAM **store-and-forward** buffer that survives connectivity loss and back-fills on reconnect — or, with
no `secrets.h`, prints to serial (Phase-0 bench mode). **Next:** TLS/mqtts with per-device client
certs, NVS-persisted config + buffer (survive power loss), and OTA apply.
