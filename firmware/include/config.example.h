// Copy to firmware/secrets.h (gitignored) and fill in to enable the WiFi + MQTT uplink.
// Without this file the firmware still builds and runs, printing telemetry to serial (Phase 0).
//
// ESP8266 + motor, no sensors? See DEMO-ESP8266.md — build with `pio run -e esp8266-demo`.
#pragma once

// BOTH must be the UUIDs from the app's device registration ("provisioning material"),
// NOT the printed serial — telemetry is matched to the client's tank through the deviceId.
#define AQUAMON_ORG_ID "11111111-1111-1111-1111-111111111111"
#define AQUAMON_DEVICE_ID "22222222-2222-2222-2222-222222222222"

#define WIFI_SSID "your-ssid"        // 2.4 GHz (ESP8266/ESP32 have no 5 GHz)
#define WIFI_PASSWORD "your-password"

// The PLATFORM endpoint the MCU pushes realtime updates to: your PC's LAN IP (not localhost!),
// where the EMQX broker listens on 1883. Start the API with MQTT_PUBLIC_URL=mqtt://<this-ip>:1883
// so registration hands out the same address. Staging/prod: mqtts:// with per-device certs.
#define MQTT_HOST "192.168.1.100"
#define MQTT_PORT 1883

// Optional broker auth (leave undefined for an anonymous dev broker).
// #define MQTT_USERNAME "device-user"
// #define MQTT_PASSWORD "device-pass"

// ── On-device technician portal (HTTP, admin-only) ───────────────────────────
// Served the moment the controller has power + WiFi: controller ID, live sensor status,
// PUMP ON/OFF buttons, connectivity. Static login for AquaMon staff — CHANGE the password.
// The controller ID is AUTO-GENERATED from the chip (unique, e.g. "AQM-3F2A9C") unless you
// pin one explicitly with AQUAMON_SERIAL.
// #define AQUAMON_SERIAL "AQM-CUSTOM-01"
#define AQUAMON_RESERVOIR_NAME "North Tank"  // reservoir this controller is bound to
#define PORTAL_USER "admin"
#define PORTAL_PASS "change-me-on-deploy"
// The portal is served on BOTH ports (so a busy/blocked port never locks you out):
//   http://<board-ip>/   and   http://<board-ip>:8080/
// #define AQUAMON_PORTAL_PORT 80
// #define AQUAMON_PORTAL_PORT2 8080   // set 0 to serve the primary port only

// ── Pump relay (see DEMO-ESP8266.md for wiring) ───────────────────────────────
// #define AQUAMON_PUMP_PIN 5                  // default: D1 on ESP8266, GPIO26 on ESP32
// #define AQUAMON_PUMP_ACTIVE_HIGH 1
// #define AQUAMON_PUMP_ON_BELOW_PCT 20.0f     // autonomy defaults until the app syncs config
// #define AQUAMON_PUMP_OFF_AT_PCT 95.0f

// ── Optional store-and-forward tuning (sensible defaults in main.cpp) ─────────
// #define AQUAMON_SAMPLE_INTERVAL_MS 5000     // how often the sensor is read & buffered
// #define AQUAMON_REPORT_INTERVAL_MS 15000    // how often a connected device flushes a batch
// #define AQUAMON_STATUS_INTERVAL_MS 30000    // heartbeat (retained status) cadence
// #define AQUAMON_BUFFER_CAPACITY 720         // offline ring-buffer depth (720×5s ≈ 1 h)
// #define AQUAMON_BACKFILL_BATCH 10           // samples per back-fill publish (×3 readings each)
// #define AQUAMON_NTP_SERVER "pool.ntp.org"   // time source for real measurement timestamps
