// AquaMon ESP32/ESP8266 edge controller — store-and-forward telemetry.
//
// Reads a real level sensor through the portable `aquamon_sensors` library and
// reports it in the SHARED telemetry contract (packages/shared-types, mirrored
// in include/contract.h). The sensor is chosen at build time so the SAME
// application code runs with any sensor on any supported MCU:
//
//   (default)                       JSN-SR04T ultrasonic        (<6 m)
//   -DAQUAMON_SENSOR_RADAR_ANALOG   80 GHz radar via 4–20 mA    (>6 m)
//   -DAQUAMON_SENSOR_RADAR_MODBUS   80 GHz radar via RS485 Modbus
//
// Connectivity is resilient by design (the lifecycle the product spec calls
// for):
//   • Sampling never stops. The sensor is read every AQUAMON_SAMPLE_INTERVAL_MS
//   regardless of link
//     state and each reading is parked in a RAM ring buffer (aquamon_buffer.h).
//   • Offline (no WiFi / no broker) the device keeps buffering — even from a
//   cold boot that has never
//     seen WiFi. Timestamps are monotonic now, resolved to real epoch once NTP
//     is obtained.
//   • On (re)connect it refreshes its status (retained, with LWT for clean drop
//   detection), emits a
//     `power_restored` event declaring the gap, then BACK-FILLS the buffered
//     history in batches with correct measurement times. The cloud/app sees the
//     device come back and the missed data appear.
//
// Build with no secrets.h → networking is skipped and telemetry prints to
// serial (Phase-0 behaviour), so `pio run` works out of the box. Copy
// include/config.example.h → secrets.h to enable WiFi+MQTT.

#include <Arduino.h>
#include <ArduinoJson.h>

#include "ILevelSensor.h"
#include "aquamon_buffer.h"
#include "aquamon_clock.h"
#include "aquamon_level_math.h"
#include "contract.h"

// Optional local secrets (gitignored). Defining WIFI_SSID there switches on the
// network path.
#if defined(__has_include)
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#endif

// ── Identity & geometry (override via build flags or secrets.h) ──────────────
#ifndef AQUAMON_ORG_ID
#define AQUAMON_ORG_ID "11111111-1111-1111-1111-111111111111"
#endif
#ifndef AQUAMON_DEVICE_ID
#define AQUAMON_DEVICE_ID "esp32-devkit-01"
#endif
#ifndef AQUAMON_SENSOR_ID
#define AQUAMON_SENSOR_ID "level-0"
#endif
// Physical controller ID. If AQUAMON_SERIAL is NOT defined in secrets.h, a unique short ID is
// auto-generated from the chip's factory identifier at boot (e.g. "AQM-3F2A9C") — stable across
// reflashes, guaranteed unique per chip. It is what the technician reads off the device portal
// and types into AquaMon when claiming the controller for a client's tank.
// Reservoir this controller is bound to (shown on the on-device portal).
#ifndef AQUAMON_RESERVOIR_NAME
#define AQUAMON_RESERVOIR_NAME "Unassigned"
#endif
// On-device technician portal credentials (HTTP Basic Auth) — CHANGE in
// secrets.h before deploy.
#ifndef PORTAL_USER
#define PORTAL_USER "admin"
#endif
#ifndef PORTAL_PASS
#define PORTAL_PASS "aquamon-admin"
#endif
#ifndef AQUAMON_PORTAL_PORT
#define AQUAMON_PORTAL_PORT 80
#endif
// The portal is ALSO served on this second port, so a busy/blocked port 80 never locks you out
// (http://<ip>/ and http://<ip>:8080/ both work). Set to 0 to serve on the primary port only.
#ifndef AQUAMON_PORTAL_PORT2
#define AQUAMON_PORTAL_PORT2 8080
#endif
// ── Pump relay (fill pump driven by this controller) ─────────────────────────
#ifndef AQUAMON_PUMP_PIN
#if defined(ESP8266)
#define AQUAMON_PUMP_PIN 5  // NodeMCU D1 — safe on boot, drives a relay/MOSFET
#else
#define AQUAMON_PUMP_PIN 26 // ESP32 relay GPIO
#endif
#endif
#ifndef AQUAMON_PUMP_ACTIVE_HIGH
#define AQUAMON_PUMP_ACTIVE_HIGH 1
#endif
// Autonomy defaults (overridden from the app via set_config, persisted on the MCU):
#ifndef AQUAMON_PUMP_ON_BELOW_PCT
#define AQUAMON_PUMP_ON_BELOW_PCT 20.0f
#endif
#ifndef AQUAMON_PUMP_OFF_AT_PCT
#define AQUAMON_PUMP_OFF_AT_PCT 95.0f
#endif
#ifndef AQUAMON_EMPTY_DISTANCE_M
#define AQUAMON_EMPTY_DISTANCE_M 3.0f // sensor → bottom (tank empty)
#endif
#ifndef AQUAMON_FULL_DISTANCE_M
#define AQUAMON_FULL_DISTANCE_M 0.3f // sensor → surface (tank full)
#endif
#ifndef AQUAMON_SAMPLE_INTERVAL_MS
#define AQUAMON_SAMPLE_INTERVAL_MS 5000UL
#endif
// How often a connected device flushes buffered samples and beats its
// heartbeat.
#ifndef AQUAMON_REPORT_INTERVAL_MS
#define AQUAMON_REPORT_INTERVAL_MS 15000UL
#endif
#ifndef AQUAMON_STATUS_INTERVAL_MS
#define AQUAMON_STATUS_INTERVAL_MS 30000UL
#endif
// Local store-and-forward depth. 720 × 5 s ≈ 1 h of history (≈12 KB RAM).
// Override for tighter MCUs.
#ifndef AQUAMON_BUFFER_CAPACITY
#define AQUAMON_BUFFER_CAPACITY 720
#endif
// Readings per back-fill publish. Each sample emits 2 readings; keep batch×2
// within MQTT_BUFFER.
#ifndef AQUAMON_BACKFILL_BATCH
#define AQUAMON_BACKFILL_BATCH 10  // 3 readings/sample × 10 stays under the 4 KB MQTT buffer
#endif
#ifndef AQUAMON_MQTT_BUFFER
#define AQUAMON_MQTT_BUFFER 4096
#endif
#ifndef AQUAMON_WIFI_RETRY_MS
#define AQUAMON_WIFI_RETRY_MS 10000UL
#endif
#ifndef AQUAMON_MQTT_RETRY_MS
#define AQUAMON_MQTT_RETRY_MS 5000UL
#endif

// Networking is available only on the WiFi-capable cores, and only when creds
// were provided.
#if (defined(ESP32) || defined(ESP8266)) && defined(WIFI_SSID)
#define AQUAMON_NET 1
#else
#define AQUAMON_NET 0
#endif

#if AQUAMON_NET
#if defined(ESP32)
#include <WiFi.h>
#include <HTTPClient.h>
#elif defined(ESP8266)
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#endif
#include <EEPROM.h>
#include "DevicePortal.h"
#include <PubSubClient.h>
#if defined(AQUAMON_TLS)
#include <WiFiClientSecure.h>
#endif
#include <time.h>
#ifndef MQTT_PORT
#define MQTT_PORT 1883
#endif
#ifndef AQUAMON_NTP_SERVER
#define AQUAMON_NTP_SERVER "pool.ntp.org"
#endif
// The AquaMon API the device sends its claim request to (defaults to the broker host : 3100).
#ifndef AQUAMON_API_HOST
#define AQUAMON_API_HOST MQTT_HOST
#endif
#ifndef AQUAMON_API_PORT
#define AQUAMON_API_PORT 3100
#endif
#endif

// ── Sensor selection & wiring (override pins via build flags) ────────────────
#if defined(AQUAMON_SENSOR_RADAR_ANALOG)
#include "RadarAnalogSensor.h"
#ifndef AQUAMON_RADAR_ADC_PIN
#define AQUAMON_RADAR_ADC_PIN 34
#endif
#ifndef AQUAMON_RADAR_SENSE_OHMS
#define AQUAMON_RADAR_SENSE_OHMS 150.0f
#endif
#ifndef AQUAMON_RADAR_DIST_AT_4MA
#define AQUAMON_RADAR_DIST_AT_4MA 30.0f // far end at 4 mA (distance mode)
#endif
#ifndef AQUAMON_RADAR_DIST_AT_20MA
#define AQUAMON_RADAR_DIST_AT_20MA 0.0f // near end at 20 mA
#endif
static aquamon::RadarAnalogSensor g_sensor(AQUAMON_RADAR_ADC_PIN,
                                           AQUAMON_RADAR_SENSE_OHMS,
                                           AQUAMON_RADAR_DIST_AT_4MA,
                                           AQUAMON_RADAR_DIST_AT_20MA);

#elif defined(AQUAMON_SENSOR_RADAR_MODBUS)
#include "ModbusRtuMaster.h"
#include "RadarModbusSensor.h"
#ifndef AQUAMON_RS485_DE_PIN
#define AQUAMON_RS485_DE_PIN 4
#endif
#if defined(ESP32)
#define AQUAMON_RS485_SERIAL Serial2
#else
#define AQUAMON_RS485_SERIAL Serial1
#endif
static aquamon::ModbusRtuMaster g_modbus(AQUAMON_RS485_SERIAL,
                                         AQUAMON_RS485_DE_PIN);
static aquamon::RadarModbusSensor g_sensor(g_modbus,
                                           aquamon::RadarModbusConfig{});

#elif defined(AQUAMON_SENSOR_SIM)
// Hardware-free demo: the level is simulated (pump fills, consumption drains) so the FULL
// firmware — sync, back-fill, thresholds, autonomous pump — runs on a bare board + motor.
#include "SimulatedLevelSensor.h"
static aquamon::SimulatedLevelSensor g_sensor(AQUAMON_EMPTY_DISTANCE_M,
                                              AQUAMON_FULL_DISTANCE_M);

#else // default: JSN-SR04T
#define AQUAMON_SENSOR_JSN 1
#include "JsnSr04tSensor.h"
#ifndef AQUAMON_JSN_TRIG_PIN
#if defined(ESP8266)
#define AQUAMON_JSN_TRIG_PIN 14 // D5 (keeps D1 free for the pump relay)
#else
#define AQUAMON_JSN_TRIG_PIN 5
#endif
#endif
#ifndef AQUAMON_JSN_ECHO_PIN
#if defined(ESP8266)
#define AQUAMON_JSN_ECHO_PIN 12 // D6
#else
#define AQUAMON_JSN_ECHO_PIN 18
#endif
#endif
static aquamon::JsnSr04tSensor g_sensor(AQUAMON_JSN_TRIG_PIN,
                                        AQUAMON_JSN_ECHO_PIN);
#endif

// ── Shared state ─────────────────────────────────────────────────────────────
static aquamon::ILevelSensor *g_level = &g_sensor;
static aquamon::SampleRingBuffer<AQUAMON_BUFFER_CAPACITY> g_buffer;
static aquamon::MonotonicClock g_mono;
static aquamon::EpochMapper g_epoch;

// ── Dynamic cloud identity ───────────────────────────────────────────────────
// The device's tenant identity (org + device UUID) is RUNTIME state, not baked in: it comes from
// the claim/approval flow and is persisted in flash, so a controller can be added to a client's
// account with no reflash. A compile-time AQUAMON_DEVICE_ID (secrets.h) is used only as a fallback.
// Topics are rebuilt whenever the identity changes.
static String g_orgId;
static String g_deviceId;
static String g_telemetryTopic, g_statusTopic, g_eventsTopic, g_commandsTopic;
static bool g_claimed = false;

static void rebuildTopics() {
  g_telemetryTopic = aquamon::telemetryTopic(g_orgId, g_deviceId);
  g_statusTopic = aquamon::statusTopic(g_orgId, g_deviceId);
  g_eventsTopic = aquamon::eventsTopic(g_orgId, g_deviceId);
  g_commandsTopic = aquamon::commandsTopic(g_orgId, g_deviceId);
}

static uint32_t g_lastSampleMs = 0;
static uint32_t g_lastReportMs = 0;
static uint32_t g_lastStatusMs = 0;

// Most-recent reading, surfaced live on the on-device portal.
static float g_lastLevel = NAN;
static float g_lastDistanceMm = NAN;
static uint64_t g_lastSampleMono = 0;

// Controller ID: explicit AQUAMON_SERIAL wins; otherwise derived from the chip's unique factory
// id — "AQM-" + 6 hex digits. Unique per physical chip, identical across reflashes.
static String controllerId() {
#ifdef AQUAMON_SERIAL
  return String(AQUAMON_SERIAL);
#else
#if defined(ESP8266)
  uint32_t uid = ESP.getChipId();
#elif defined(ESP32)
  uint32_t uid = (uint32_t)(ESP.getEfuseMac() >> 24);
#else
  uint32_t uid = 0;
#endif
  char buf[16];
  snprintf(buf, sizeof(buf), "AQM-%06X", (unsigned)(uid & 0xFFFFFF));
  return String(buf);
#endif
}
static String g_serial; // assigned in setup()

// Reservoir binding + geometry, pushed from the cloud when the device is attached to a tank.
// Geometry is what converts the sensor distance to a level %: empty = sensor→bottom (0%),
// full = sensor→surface (100%). Defaults until a reservoir is assigned.
static String g_reservoirName = AQUAMON_RESERVOIR_NAME;
static float g_emptyM = AQUAMON_EMPTY_DISTANCE_M;
static float g_fullM = AQUAMON_FULL_DISTANCE_M;

// ── Pump — the regulation loop lives ON this controller ─────────────────────
// The app can drive the relay and set mode/thresholds remotely, but the decision loop runs
// here against the local sensor reading: with `auto` the pump starts below `g_pumpOnBelow`
// and stops at `g_pumpOffAt` (tank full) with NO cloud round-trip — so a connectivity loss
// never overfills or drains a tank. Config persists in flash (ESP32 NVS) across reboots.
static bool g_pumpOn = false;
static bool g_pumpAuto = true;
static float g_pumpOnBelow = AQUAMON_PUMP_ON_BELOW_PCT;
static float g_pumpOffAt = AQUAMON_PUMP_OFF_AT_PCT;

#if defined(ESP32)
#include <Preferences.h>
static Preferences g_prefs;
static void savePumpConfig() {
  g_prefs.begin("aquamon", false);
  g_prefs.putBool("pAuto", g_pumpAuto);
  g_prefs.putFloat("pOn", g_pumpOnBelow);
  g_prefs.putFloat("pOff", g_pumpOffAt);
  g_prefs.end();
}
static void loadPumpConfig() {
  g_prefs.begin("aquamon", false);
  g_pumpAuto = g_prefs.getBool("pAuto", g_pumpAuto);
  g_pumpOnBelow = g_prefs.getFloat("pOn", g_pumpOnBelow);
  g_pumpOffAt = g_prefs.getFloat("pOff", g_pumpOffAt);
  g_prefs.end();
}
#else
static void savePumpConfig() {}
static void loadPumpConfig() {}
#endif

static void publishPumpEvent(bool on, const char *reason);  // defined per transport below

/** Drive the relay + record the flip (event when online; always in the sample buffer). */
static void applyPump(bool on, const char *reason) {
  if (g_pumpOn == on)
    return;
  g_pumpOn = on;
#if AQUAMON_PUMP_PIN >= 0
  digitalWrite(AQUAMON_PUMP_PIN,
               (on == (bool)AQUAMON_PUMP_ACTIVE_HIGH) ? HIGH : LOW);
#endif
  Serial.printf("[pump] %s — %s\n", on ? "ON" : "OFF", reason);
  // Snapshot immediately so the state flip reaches the cloud on the next flush
  // (and survives in the offline buffer if there is no link right now).
  aquamon::Sample s;
  s.monoMs = g_mono.now();
  s.distanceMm = isnan(g_lastDistanceMm) ? 0.0f : g_lastDistanceMm;
  s.levelPercent = isnan(g_lastLevel) ? 0.0f : g_lastLevel;
  s.pumpOn = g_pumpOn;
  g_buffer.push(s);
  publishPumpEvent(on, reason);
}

#if AQUAMON_NET
#if defined(AQUAMON_TLS)
// Cloud endpoints (HiveMQ broker, Render API) require TLS. setInsecure() skips X.509 chain validation
// — on the ESP8266 the security boundary is the MQTT username/password + per-tenant topic ACLs; full
// certificate pinning is future work. setBufferSizes trims the BearSSL RAM footprint so a persistent
// TLS MQTT link + brief TLS HTTP calls both fit in the ESP8266's heap.
#if defined(ESP8266)
static BearSSL::WiFiClientSecure g_wifiClient;
using AquaHttpClient = BearSSL::WiFiClientSecure;
#else
static WiFiClientSecure g_wifiClient;
using AquaHttpClient = WiFiClientSecure;
#endif
// rxBuf sizes the BearSSL receive buffer. The ESP8266 only has ~20 KB free heap here, so we can't use
// a full 16 KB record buffer (it OOMs). 4 KB holds Cloudflare's (Render) and HiveMQ's TLS cert records
// while leaving heap headroom. HTTP calls are transient (buffer freed after); the MQTT link is
// persistent but only connects once the HTTP claim phase is done, so they don't overlap heavily.
static inline void aquaPrepTls(AquaHttpClient &c, int rxBuf = 4096) {
  c.setInsecure();
#if defined(ESP8266)
  c.setBufferSizes(rxBuf, 512);
#endif
}
#else
static WiFiClient g_wifiClient;
using AquaHttpClient = WiFiClient;
static inline void aquaPrepTls(AquaHttpClient &, int = 0) {}
#endif
static PubSubClient g_mqtt(g_wifiClient);
static uint32_t g_lastWifiAttempt = 0;
static uint32_t g_lastMqttAttempt = 0;
static bool g_wasOnline =
    false; // were we publishing last loop? (to detect the reconnect edge)
static bool g_everConnected =
    false; // for the very first connect after a cold/offline boot
#endif

// Epoch ms with a safe floor so payloads validate even before the first NTP
// sync (schema rejects timestamps before 2020). Real times replace this the
// instant the clock is mapped.
static uint64_t epochNow() {
  const uint64_t mono = g_mono.now();
  if (g_epoch.synced())
    return g_epoch.toEpochMs(mono);
  return 1750000000000ULL +
         mono; // monotonic placeholder within the contract's allowed range
}

// ── Sampling — always runs, link up or down ──────────────────────────────────
static void sampleOnce() {
#if defined(AQUAMON_SENSOR_SIM)
  g_sensor.setPumpState(g_pumpOn); // the sim fills/drains based on the real relay state
#endif
  float distanceM;
  if (!g_level->readDistanceMeters(distanceM)) {
    Serial.println(
        "[warn] sensor read failed (timeout / out-of-range / fault)");
    return;
  }
  const float levelPercent =
      aquamon::distanceToLevelPercent(distanceM, g_emptyM, g_fullM);

  g_lastLevel = levelPercent;
  g_lastDistanceMm = distanceM * 1000.0f;

  // Autonomous pump regulation — runs on every sample, connected or not.
  if (g_pumpAuto) {
    if (g_pumpOn && levelPercent >= g_pumpOffAt)
      applyPump(false, "auto: tank full");
    else if (!g_pumpOn && levelPercent <= g_pumpOnBelow)
      applyPump(true, "auto: level low");
  }

  aquamon::Sample s;
  s.monoMs = g_mono.now();
  s.distanceMm = distanceM * 1000.0f;
  s.levelPercent = levelPercent;
  s.pumpOn = g_pumpOn;
  g_buffer.push(s);

  g_lastSampleMono = s.monoMs;

  Serial.printf("[sample] level=%.1f%% dist=%.0fmm buffered=%u\n", levelPercent,
                s.distanceMm, (unsigned)g_buffer.size());
}

// Append the two readings (percent + distance) for one sample to a telemetry
// readings array. A reading that sat in the buffer through an outage is flagged
// `stale` (the contract's quality flag for back-filled data) so the cloud can
// tell replayed history apart from live measurements.
static void addReadings(JsonArray &readings, const aquamon::Sample &s) {
  const uint64_t ts =
      g_epoch.synced() ? g_epoch.toEpochMs(s.monoMs) : epochNow();
  const bool stale =
      epochNow() > ts + (uint64_t)AQUAMON_REPORT_INTERVAL_MS * 3ULL;
  const char *quality = stale ? "stale" : "ok";
  JsonObject r1 = readings.add<JsonObject>();
  r1["sensorId"] = AQUAMON_SENSOR_ID;
  r1["metric"] = aquamon::metric::kWaterLevelPercent;
  r1["value"] = s.levelPercent;
  r1["ts"] = ts;
  r1["quality"] = quality;
  JsonObject r2 = readings.add<JsonObject>();
  r2["sensorId"] = AQUAMON_SENSOR_ID;
  r2["metric"] = aquamon::metric::kWaterLevelDistanceMm;
  r2["value"] = s.distanceMm;
  r2["ts"] = ts;
  r2["quality"] = quality;
  JsonObject r3 = readings.add<JsonObject>();
  r3["sensorId"] = "pump-0";
  r3["metric"] = aquamon::metric::kPumpState;
  r3["value"] = s.pumpOn ? 1 : 0;
  r3["ts"] = ts;
  r3["quality"] = quality;
}

#if AQUAMON_NET
// ── Networking ───────────────────────────────────────────────────────────────
static bool publishJson(const String &topic, const JsonDocument &doc,
                        bool retain) {
  static char buf[AQUAMON_MQTT_BUFFER];
  const size_t n = serializeJson(doc, buf, sizeof(buf));
  if (n == 0 || n >= sizeof(buf)) {
    Serial.println("[warn] payload exceeds MQTT buffer — dropped");
    return false;
  }
  return g_mqtt.publish(topic.c_str(), reinterpret_cast<const uint8_t *>(buf),
                        n, retain);
}

static const String apiBase(); // defined below (device-first HTTP base URL)

// Fallback time source: many home routers / ISPs block outbound NTP (UDP 123),
// which would leave every reading stuck on the placeholder epoch and invisible on
// the dashboard's recent-window charts. The controller already speaks HTTP to the
// AquaMon API for claims, so we borrow the server's wall-clock from /provisioning/time.
static bool syncClockHttp() {
  if (WiFi.status() != WL_CONNECTED)
    return false;
  AquaHttpClient client;
  aquaPrepTls(client);
  HTTPClient http;
  http.setTimeout(4000);
  if (!http.begin(client, apiBase() + "/provisioning/time"))
    return false;
  const int code = http.GET();
  bool ok = false;
  if (code == 200) {
    JsonDocument doc;
    if (deserializeJson(doc, http.getString()) == DeserializationError::Ok) {
      const uint64_t ms = doc["epochMs"].as<uint64_t>();
      if (ms > 1700000000000ULL) { // sane (post-2023) wall clock
        g_epoch.sync(ms, g_mono.now());
        Serial.printf("[net] clock synced via server: epoch=%llu\n",
                      (unsigned long long)g_epoch.toEpochMs(g_mono.now()));
        ok = true;
      }
    }
  }
  http.end();
  return ok;
}

static void syncClock() {
  if (g_epoch.synced())
    return; // already mapped; skip the blocking probe on every reconnect
  configTime(0, 0, AQUAMON_NTP_SERVER);
  // Brief, bounded wait — we only need a single good reading. If NTP is blocked or
  // slow, fall back to the AquaMon server's clock over HTTP (always LAN-reachable).
  for (int i = 0; i < 24; ++i) { // ~6 s
    const time_t t = time(nullptr);
    if (t > 1700000000) { // 2023-11 — clock is real
      g_epoch.sync(static_cast<uint64_t>(t) * 1000ULL, g_mono.now());
      Serial.printf("[net] clock synced: epoch=%llu offset=%lldms\n",
                    (unsigned long long)g_epoch.toEpochMs(g_mono.now()),
                    (long long)g_epoch.offsetMs());
      return;
    }
    delay(250);
  }
  Serial.println("[net] NTP timed out — trying AquaMon server clock...");
  if (!syncClockHttp())
    Serial.println("[net] server clock unavailable — will retry on next connect");
}

static void publishStatus(bool online) {
  JsonDocument doc;
  doc["v"] = aquamon::kSchemaVersion;
  doc["deviceId"] = g_deviceId;
  doc["online"] = online;
  doc["firmwareVersion"] = AQUAMON_FW_VERSION;
  doc["connMode"] = "wifi";
  doc["uptimeS"] = (uint32_t)(g_mono.now() / 1000ULL);
  doc["bufferedReadings"] = (uint32_t)g_buffer.size();
#if defined(ESP32) || defined(ESP8266)
  doc["freeHeapBytes"] = (uint32_t)ESP.getFreeHeap();
  doc["signalStrengthDbm"] = (int)WiFi.RSSI();
#endif
  doc["ts"] = epochNow();
  publishJson(g_statusTopic, doc, /*retain=*/true);
}

// Tell the cloud we re-appeared after an outage, declaring how much history we
// are about to replay.
static void publishReconnectEvent(uint32_t backlog, uint32_t dropped) {
  JsonDocument doc;
  doc["v"] = aquamon::kSchemaVersion;
  doc["deviceId"] = g_deviceId;
  doc["type"] = "power_restored";
  doc["severity"] = "info";
  doc["local"] = true;
  String msg =
      "link restored; back-filling " + String(backlog) + " buffered readings";
  if (dropped > 0)
    msg += " (" + String(dropped) + " dropped during outage)";
  doc["message"] = msg;
  doc["ts"] = epochNow();
  publishJson(g_eventsTopic, doc, /*retain=*/false);
}

// Flush up to one batch of buffered samples. Returns true if it published
// something.
static bool flushBatch() {
  if (g_buffer.empty() || !g_mqtt.connected())
    return false;

  const size_t batch = g_buffer.size() < (size_t)AQUAMON_BACKFILL_BATCH
                           ? g_buffer.size()
                           : (size_t)AQUAMON_BACKFILL_BATCH;

  JsonDocument doc;
  doc["v"] = aquamon::kSchemaVersion;
  doc["deviceId"] = g_deviceId;
  doc["sentAt"] = epochNow();
  JsonArray readings = doc["readings"].to<JsonArray>();
  for (size_t i = 0; i < batch; ++i) {
    aquamon::Sample s;
    g_buffer.peek(i, s);
    addReadings(readings, s);
  }

  if (!publishJson(g_telemetryTopic, doc, /*retain=*/false))
    return false;
  g_buffer.popFront(batch);
  Serial.printf("[net] flushed %u samples; %u remaining\n", (unsigned)batch,
                (unsigned)g_buffer.size());
  return true;
}

// ── Pump uplink + downlink commands ──────────────────────────────────────────
static void publishPumpEvent(bool on, const char *reason) {
  if (!g_mqtt.connected())
    return; // the flip is still recorded in the sample buffer for back-fill
  JsonDocument doc;
  doc["v"] = aquamon::kSchemaVersion;
  doc["deviceId"] = g_deviceId;
  doc["type"] = on ? "pump_on" : "pump_off";
  doc["severity"] = "info";
  doc["local"] = true;
  doc["message"] = reason;
  doc["ts"] = epochNow();
  publishJson(g_eventsTopic, doc, /*retain=*/false);
  g_lastReportMs = 0; // flush the state snapshot on the next loop tick
}

static void publishCommandResult(const char *commandId, const char *msg) {
  JsonDocument doc;
  doc["v"] = aquamon::kSchemaVersion;
  doc["deviceId"] = g_deviceId;
  doc["type"] = "command_result";
  doc["severity"] = "info";
  doc["local"] = false;
  if (commandId[0] != '\0')
    doc["commandId"] = commandId;
  doc["message"] = msg;
  doc["ts"] = epochNow();
  publishJson(g_eventsTopic, doc, /*retain=*/false);
}

// Downlink handler: pump_control {on|off|auto} + set_config {pumpMode, thresholds}.
// Everything is applied AND persisted locally, so the controller keeps enforcing the
// latest instruction entirely on its own if connectivity is lost afterwards.
static void onMqttMessage(char *topic, uint8_t *payload, unsigned int len) {
  if (g_commandsTopic != topic)
    return;
  JsonDocument doc;
  if (deserializeJson(doc, payload, len) != DeserializationError::Ok)
    return;
  const char *cid = doc["commandId"] | "";
  JsonObject cmd = doc["command"].as<JsonObject>();
  const char *type = cmd["type"] | "";

  if (strcmp(type, "pump_control") == 0) {
    const char *action = cmd["action"] | "";
    if (strcmp(action, "on") == 0) {
      g_pumpAuto = false; // an explicit drive is a manual override
      applyPump(true, "manual: remote command");
    } else if (strcmp(action, "off") == 0) {
      g_pumpAuto = false;
      applyPump(false, "manual: remote command");
    } else if (strcmp(action, "auto") == 0) {
      g_pumpAuto = true;
    }
    savePumpConfig();
    publishCommandResult(cid, g_pumpOn ? "pump is ON" : "pump is OFF");

  } else if (strcmp(type, "set_config") == 0) {
    JsonObject cfg = cmd["config"].as<JsonObject>();
    if (!cfg["pumpMode"].isNull())
      g_pumpAuto = strcmp(cfg["pumpMode"] | "auto", "auto") == 0;
    if (!cfg["pumpOnBelowPercent"].isNull())
      g_pumpOnBelow = cfg["pumpOnBelowPercent"].as<float>();
    if (!cfg["pumpOffAtPercent"].isNull())
      g_pumpOffAt = cfg["pumpOffAtPercent"].as<float>();
    // Reservoir binding — name + geometry pushed when attached to a tank.
    if (!cfg["reservoirName"].isNull())
      g_reservoirName = String((const char *)(cfg["reservoirName"] | ""));
    if (!cfg["emptyDistanceM"].isNull())
      g_emptyM = cfg["emptyDistanceM"].as<float>();
    if (!cfg["fullDistanceM"].isNull())
      g_fullM = cfg["fullDistanceM"].as<float>();
#if defined(AQUAMON_SENSOR_SIM)
    g_sensor.setGeometry(g_emptyM, g_fullM); // keep the sim's mapping consistent
#endif
    savePumpConfig();
    Serial.printf("[cfg] reservoir='%s' pump=%s on<%.0f%% off>=%.0f%%\n",
                  g_reservoirName.c_str(), g_pumpAuto ? "auto" : "manual", g_pumpOnBelow,
                  g_pumpOffAt);
    publishCommandResult(cid, "config applied on controller");
  }
}

static void onConnected() {
  Serial.println("[net] MQTT connected");
  syncClock();

  // Listen for pump / config commands addressed to this controller.
  g_mqtt.subscribe(g_commandsTopic.c_str(), 1);

  const uint32_t backlog = g_buffer.size();
  const uint32_t dropped = g_buffer.dropped();
  publishStatus(/*online=*/true); // retained: refreshes device details in the
                                  // app immediately

  // If we are coming back from an outage (or a cold offline boot) with parked
  // data, announce it.
  if (g_everConnected ? backlog > 0 : (backlog > 0 || dropped > 0)) {
    publishReconnectEvent(backlog, dropped);
  }
  g_everConnected = true;
  g_wasOnline = true;
}

static bool ensureWifi(uint32_t now) {
  if (WiFi.status() == WL_CONNECTED)
    return true;
  if (now - g_lastWifiAttempt < AQUAMON_WIFI_RETRY_MS && g_lastWifiAttempt != 0)
    return false;
  g_lastWifiAttempt = now;
  Serial.printf("[net] connecting WiFi SSID=%s\n", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  return false; // non-blocking; status checked next loop
}

static bool ensureMqtt(uint32_t now) {
  if (g_mqtt.connected())
    return true;
  if (now - g_lastMqttAttempt < AQUAMON_MQTT_RETRY_MS && g_lastMqttAttempt != 0)
    return false;
  g_lastMqttAttempt = now;

  // Last Will: if we drop without a clean disconnect, the broker publishes a
  // retained offline status so the cloud flips us offline promptly (no waiting
  // for a stale-timeout).
  static char will[160];
  JsonDocument w;
  w["v"] = aquamon::kSchemaVersion;
  w["deviceId"] = g_deviceId;
  w["online"] = false;
  w["ts"] = epochNow();
  serializeJson(w, will, sizeof(will));

  const String clientId = String("aquamon-") + g_deviceId;
  Serial.println("[net] connecting MQTT...");
  bool ok;
#if defined(MQTT_USERNAME)
  ok = g_mqtt.connect(clientId.c_str(), MQTT_USERNAME, MQTT_PASSWORD,
                      g_statusTopic.c_str(), 1, true, will);
#else
  ok = g_mqtt.connect(clientId.c_str(), nullptr, nullptr, g_statusTopic.c_str(),
                      1, true, will);
#endif
  if (ok) {
    onConnected();
  } else {
    Serial.printf("[net] MQTT connect failed rc=%d\n", g_mqtt.state());
  }
  return ok;
}

// ── Device-first claim flow ──────────────────────────────────────────────────
// The controller announces itself to the AquaMon API (its serial + the client's email); the client
// approves it in the dashboard; the device then receives its assigned org/device identity and starts
// reporting — no reflash. Identity persists in flash (EEPROM), so it survives reboots.
enum ClaimState { CLAIM_NONE, CLAIM_PENDING, CLAIM_DONE };
static ClaimState g_claimState = CLAIM_NONE;
static String g_pollSecret;
static String g_claimError;
static uint32_t g_lastPollMs = 0;

// Fixed-layout identity record in EEPROM (UUIDs are always 36 chars).
struct StoredId {
  uint32_t magic;
  char orgId[40];
  char deviceId[40];
};
static const uint32_t kIdMagic = 0xA9A00001;

static void saveIdentity() {
  StoredId s{};
  s.magic = kIdMagic;
  strncpy(s.orgId, g_orgId.c_str(), sizeof(s.orgId) - 1);
  strncpy(s.deviceId, g_deviceId.c_str(), sizeof(s.deviceId) - 1);
  EEPROM.begin(512);
  EEPROM.put(0, s);
  EEPROM.commit();
  EEPROM.end();
}

// Returns true if a stored identity was loaded.
static bool loadIdentity() {
  StoredId s{};
  EEPROM.begin(512);
  EEPROM.get(0, s);
  EEPROM.end();
  if (s.magic == kIdMagic && s.orgId[0] && s.deviceId[0]) {
    g_orgId = s.orgId;
    g_deviceId = s.deviceId;
    return true;
  }
  return false;
}

// Local (no-cloud) config record — persisted separately from identity (EEPROM offset 128) so a
// standalone device keeps its geometry + pump settings across reboots (ESP8266 has no NVS).
struct StoredConfig {
  uint32_t magic;
  float emptyM;
  float fullM;
  float pumpOnBelow;
  float pumpOffAt;
  uint8_t pumpAuto;
  char reservoirName[48];
};
static const uint32_t kCfgMagic = 0xA9C0F160;
static const int kCfgAddr = 128;

static void saveLocalConfig() {
  StoredConfig s{};
  s.magic = kCfgMagic;
  s.emptyM = g_emptyM;
  s.fullM = g_fullM;
  s.pumpOnBelow = g_pumpOnBelow;
  s.pumpOffAt = g_pumpOffAt;
  s.pumpAuto = g_pumpAuto ? 1 : 0;
  strncpy(s.reservoirName, g_reservoirName.c_str(), sizeof(s.reservoirName) - 1);
  EEPROM.begin(512);
  EEPROM.put(kCfgAddr, s);
  EEPROM.commit();
  EEPROM.end();
}

static void loadLocalConfig() {
  StoredConfig s{};
  EEPROM.begin(512);
  EEPROM.get(kCfgAddr, s);
  EEPROM.end();
  if (s.magic != kCfgMagic) return;
  if (s.emptyM > 0.05f) g_emptyM = s.emptyM;
  if (s.fullM >= 0.0f && s.fullM < s.emptyM) g_fullM = s.fullM;
  g_pumpOnBelow = s.pumpOnBelow;
  g_pumpOffAt = s.pumpOffAt;
  g_pumpAuto = s.pumpAuto != 0;
  if (s.reservoirName[0]) g_reservoirName = String(s.reservoirName);
#if defined(AQUAMON_SENSOR_SIM)
  g_sensor.setGeometry(g_emptyM, g_fullM);
#endif
}

static void applyProvisioning(JsonObjectConst p) {
  g_orgId = String((const char *)(p["orgId"] | ""));
  g_deviceId = String((const char *)(p["deviceId"] | ""));
  if (g_orgId.length() < 10 || g_deviceId.length() < 10) return;
  rebuildTopics();
  saveIdentity();
  g_claimed = true;
  g_claimState = CLAIM_DONE;
  Serial.printf("[claim] approved — org=%s device=%s (saved)\n", g_orgId.c_str(),
                g_deviceId.c_str());
  if (g_mqtt.connected()) g_mqtt.disconnect(); // reconnect with the new identity/topics
}

static const String apiBase() {
#if defined(AQUAMON_TLS)
  return String("https://") + AQUAMON_API_HOST + ":" + String(AQUAMON_API_PORT);
#else
  return String("http://") + AQUAMON_API_HOST + ":" + String(AQUAMON_API_PORT);
#endif
}

// Called from the portal when the technician submits the client's email.
static bool submitClaim(const String &email) {
  if (WiFi.status() != WL_CONNECTED) {
    g_claimError = "device offline";
    return false;
  }
  AquaHttpClient client;
  aquaPrepTls(client);
  HTTPClient http;
  http.setTimeout(15000); // tolerate a Render free-tier cold-start
  http.begin(client, apiBase() + "/provisioning/claim");
  http.addHeader("Content-Type", "application/json");
  JsonDocument body;
  body["serial"] = g_serial;
  body["requestedEmail"] = email;
  body["firmwareVersion"] = AQUAMON_FW_VERSION;
  String out;
  serializeJson(body, out);
  const int code = http.POST(out);
  const String resp = http.getString();
  http.end();

  if (code == 200 || code == 201) {
    JsonDocument d;
    if (deserializeJson(d, resp) == DeserializationError::Ok) {
      const char *st = d["status"] | "";
      if (strcmp(st, "approved") == 0) { // already linked → identity handed straight back
        applyProvisioning(d["provisioning"].as<JsonObjectConst>());
        return true;
      }
      g_pollSecret = String((const char *)(d["pollSecret"] | ""));
      g_claimState = CLAIM_PENDING;
      g_claimError = "";
      Serial.printf("[claim] request sent for %s — awaiting approval\n", email.c_str());
      return true;
    }
  }
  // Surface a useful message (e.g. 404 = no account for that email).
  JsonDocument e;
  g_claimError = (deserializeJson(e, resp) == DeserializationError::Ok)
                     ? String((const char *)(e["message"] | "request failed"))
                     : String("request failed (") + code + ")";
  Serial.printf("[claim] submit failed: %s\n", g_claimError.c_str());
  return false;
}

// Poll the pending claim; applies the identity once the client approves.
static void pollClaim() {
  if (g_claimState != CLAIM_PENDING || g_pollSecret.isEmpty()) return;
  AquaHttpClient client;
  aquaPrepTls(client);
  HTTPClient http;
  http.setTimeout(15000); // tolerate a Render free-tier cold-start on the first poll
  http.begin(client, apiBase() + "/provisioning/claim/status?serial=" + g_serial + "&secret=" +
                         g_pollSecret);
  const int code = http.GET();
  const String resp = http.getString();
  http.end();
  if (code == 200) {
    JsonDocument d;
    if (deserializeJson(d, resp) == DeserializationError::Ok &&
        strcmp(d["status"] | "", "approved") == 0) {
      applyProvisioning(d["provisioning"].as<JsonObjectConst>());
    }
  }
}

// ── On-device technician portal ──────────────────────────────────────────────
// Live snapshot consumed by the portal's /api/status (polled by the page every
// ~2.5s).
static String portalStatusJson() {
  JsonDocument d;
  const bool wifiUp = WiFi.status() == WL_CONNECTED;
  d["online"] = wifiUp;
  d["cloud"] = g_mqtt.connected();
  d["mqttRc"] = g_mqtt.state(); // diagnostics: PubSubClient state (-2 net/TLS fail, 4/5 auth, 0 ok)
#if defined(AQUAMON_TLS) && defined(ESP8266)
  d["tlsErr"] = g_wifiClient.getLastSSLError(); // BearSSL last error (0 = none)
#endif
  d["serial"] = g_serial;
  d["deviceId"] = g_deviceId;
  d["reservoir"] = g_reservoirName;
  // Claim state drives the portal's "Connect to AquaMon" panel.
  d["claimed"] = g_claimed;
  d["claimState"] = g_claimState == CLAIM_PENDING ? "pending" : (g_claimed ? "linked" : "unlinked");
  if (g_claimError.length()) d["claimError"] = g_claimError;
  d["sensor"] = g_level->name();
  d["firmware"] = AQUAMON_FW_VERSION;
  if (!isnan(g_lastLevel))
    d["levelPercent"] = g_lastLevel;
  if (!isnan(g_lastDistanceMm))
    d["distanceMm"] = g_lastDistanceMm;
  if (g_lastSampleMono > 0)
    d["lastSeenS"] = (uint32_t)((g_mono.now() - g_lastSampleMono) / 1000ULL);
  d["ssid"] = WIFI_SSID;
  d["ip"] = wifiUp ? WiFi.localIP().toString() : String("—");
  d["rssi"] = (int)WiFi.RSSI();
  d["uptimeS"] = (uint32_t)(g_mono.now() / 1000ULL);
  d["freeHeap"] = (uint32_t)ESP.getFreeHeap();
  d["buffered"] = (uint32_t)g_buffer.size();
  d["dropped"] = (uint32_t)g_buffer.dropped();
  d["pumpOn"] = g_pumpOn;
  d["pumpMode"] = g_pumpAuto ? "auto" : "manual";
  d["pumpOnBelow"] = g_pumpOnBelow;
  d["pumpOffAt"] = g_pumpOffAt;
  String out;
  serializeJson(d, out);
  return out;
}

// Manual drive from the portal page — same semantics as a remote pump_control command:
// an explicit on/off is a manual override, so the controller drops to manual mode.
static void portalPumpDrive(bool on) {
  g_pumpAuto = false;
  applyPump(on, "manual: device portal");
  savePumpConfig();
}

// Called from the portal's "Connect" panel with the client's email. Returns "" on success or an
// error message the page shows to the technician.
static String portalClaim(const String &email) {
  return submitClaim(email) ? String("") : (g_claimError.length() ? g_claimError : String("failed"));
}

// Called from the portal's "Local setup" panel — configures the device to run standalone (no cloud).
// Returns "" on success or an error message shown to the technician.
static String portalConfig(const String &jsonBody) {
  JsonDocument d;
  if (deserializeJson(d, jsonBody) != DeserializationError::Ok) return "invalid request";
  const char *name = d["name"] | "";
  const float heightCm = d["heightCm"] | 0.0f;
  const char *mode = d["mode"] | "auto";
  const float onBelow = d["onBelow"] | -1.0f;
  const float offAt = d["offAt"] | -1.0f;

  if (heightCm > 0) {
    if (heightCm < 10 || heightCm > 1000) return "tank height must be 10-1000 cm";
    g_emptyM = heightCm / 100.0f; // sensor -> bottom when empty (0%)
    g_fullM = 0.1f;               // ~10 cm sensor -> surface when full (100%)
#if defined(AQUAMON_SENSOR_SIM)
    g_sensor.setGeometry(g_emptyM, g_fullM);
#endif
  }
  if (onBelow >= 0 && offAt >= 0) {
    if (onBelow < 1 || onBelow > 99 || offAt < 1 || offAt > 100 || onBelow >= offAt)
      return "thresholds must be 1 <= on < off <= 100";
    g_pumpOnBelow = onBelow;
    g_pumpOffAt = offAt;
  }
  g_pumpAuto = strcmp(mode, "manual") != 0;
  if (name[0]) g_reservoirName = String(name);
  saveLocalConfig();
  Serial.printf("[cfg] local setup: %s  height=%.0fcm  %s  on<%.0f%% off@%.0f%%\n",
                g_reservoirName.c_str(), heightCm, g_pumpAuto ? "auto" : "manual",
                g_pumpOnBelow, g_pumpOffAt);
  return "";
}

static aquamon::DevicePortal g_portal(AQUAMON_PORTAL_PORT, AQUAMON_PORTAL_PORT2,
                                      PORTAL_USER, PORTAL_PASS, portalStatusJson,
                                      portalPumpDrive, portalClaim, portalConfig);

static void networkLoop(uint32_t now) {
  static bool wifiAnnounced = false;
  if (!ensureWifi(now)) {
    if (g_wasOnline)
      Serial.println("[net] WiFi lost — buffering locally");
    g_wasOnline = false;
    wifiAnnounced = false; // re-announce (IP may change) on reconnect
    return;
  }
  if (!wifiAnnounced) {
    wifiAnnounced = true;
    const String ip = WiFi.localIP().toString();
    Serial.printf("[net] WiFi connected — IP %s\n", ip.c_str());
    Serial.printf("[net] device portal: http://%s/  (or http://%s:%d/)  user '%s'\n",
                  ip.c_str(), ip.c_str(), (int)AQUAMON_PORTAL_PORT2, PORTAL_USER);
  }
  g_portal.begin(); // idempotent — starts the portal once WiFi is up
  g_portal.handle();

  // Until this controller is claimed by a client it has no tenant identity, so it does NOT connect
  // to the broker. It just serves its portal (where a technician submits the client's email) and
  // polls its pending claim. The moment it's approved, applyProvisioning() flips g_claimed.
  if (!g_claimed) {
    if (g_claimState == CLAIM_PENDING && now - g_lastPollMs >= 5000UL) {
      g_lastPollMs = now;
      pollClaim();
    }
    return;
  }

  if (!ensureMqtt(now)) {
    if (g_wasOnline)
      Serial.println("[net] broker lost — buffering locally");
    g_wasOnline = false;
    return;
  }
  g_mqtt.loop();

  // Drain the buffer steadily (one batch per report tick keeps each publish
  // small and the loop responsive; a long backlog flushes over several ticks).
  if (now - g_lastReportMs >= AQUAMON_REPORT_INTERVAL_MS) {
    g_lastReportMs = now;
    flushBatch();
  }
  if (now - g_lastStatusMs >= AQUAMON_STATUS_INTERVAL_MS) {
    g_lastStatusMs = now;
    publishStatus(/*online=*/true);
  }
}
#endif // AQUAMON_NET

#if !AQUAMON_NET
// No uplink in bench builds — the pump flip is still recorded in the buffer and
// printed by serialDrain, so the behaviour is observable without a broker.
static void publishPumpEvent(bool on, const char *reason) {
  (void)on;
  (void)reason;
}

// Serial sink for builds without WiFi creds (Phase-0 parity): drain the buffer
// to the console so the exact same sampling/buffering path is exercised on the
// bench without a broker.
static void serialDrain() {
  while (!g_buffer.empty()) {
    aquamon::Sample s;
    g_buffer.peek(0, s);
    JsonDocument doc;
    doc["v"] = aquamon::kSchemaVersion;
    doc["deviceId"] = g_deviceId;
    doc["sentAt"] = epochNow();
    JsonArray readings = doc["readings"].to<JsonArray>();
    addReadings(readings, s);
    Serial.print("[telemetry] topic=");
    Serial.print(g_telemetryTopic);
    Serial.print(" payload=");
    serializeJson(doc, Serial);
    Serial.println();
    g_buffer.popFront(1);
  }
}
#endif // !AQUAMON_NET

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println();
  Serial.println("AquaMon edge controller booting...");
#if defined(AQUAMON_SENSOR_SIM)
  Serial.println("=== DEMO MODE: simulated water level (no sensor attached) ===");
  Serial.println("=== the motor on the pump pin IS driven for real          ===");
#endif
  g_serial = controllerId();
  Serial.printf("controller id: %s  (register this ID in AquaMon)\n", g_serial.c_str());
  Serial.printf("firmware version: %s\n", AQUAMON_FW_VERSION);
  Serial.printf("sensor: %s\n", g_level->name());
  Serial.printf("buffer capacity: %u samples\n", (unsigned)g_buffer.capacity());
  g_mono.tick(millis());

#if defined(AQUAMON_SENSOR_RADAR_MODBUS)
  AQUAMON_RS485_SERIAL.begin(9600);
  g_modbus.begin();
#endif

  if (!g_level->begin()) {
    Serial.println("ERROR: sensor begin() failed — check wiring/config");
  }

  // Pump relay: restore the persisted regulation config, start with the pump OFF.
  loadPumpConfig();
  loadLocalConfig(); // restore standalone geometry + pump settings saved from the device portal
#if AQUAMON_PUMP_PIN >= 0
  pinMode(AQUAMON_PUMP_PIN, OUTPUT);
  digitalWrite(AQUAMON_PUMP_PIN, AQUAMON_PUMP_ACTIVE_HIGH ? LOW : HIGH);
#endif
  Serial.printf("pump: mode=%s on<%.0f%% off>=%.0f%% (pin %d)\n",
                g_pumpAuto ? "auto" : "manual", g_pumpOnBelow, g_pumpOffAt,
                (int)AQUAMON_PUMP_PIN);

  // Resolve the cloud identity: a stored claim (from a previous approval) wins; otherwise a
  // compile-time one from secrets.h. The built-in placeholder means "unclaimed" → the device waits
  // for the client to approve it via the portal before it publishes anything.
#if AQUAMON_NET
  if (loadIdentity()) {
    g_claimed = true;
    g_claimState = CLAIM_DONE;
    Serial.printf("identity: stored claim (device %s)\n", g_deviceId.c_str());
  } else {
    g_orgId = AQUAMON_ORG_ID;
    g_deviceId = AQUAMON_DEVICE_ID;
    g_claimed = String(AQUAMON_DEVICE_ID) != "esp32-devkit-01";
    if (g_claimed) g_claimState = CLAIM_DONE;
    Serial.printf("identity: %s\n",
                  g_claimed ? "compile-time (secrets.h)"
                            : "UNCLAIMED — open the portal and connect to a client account");
  }
#else
  g_orgId = AQUAMON_ORG_ID;
  g_deviceId = AQUAMON_DEVICE_ID;
  g_claimed = true;
#endif
  rebuildTopics();

#if AQUAMON_NET
#if defined(AQUAMON_TLS)
  aquaPrepTls(g_wifiClient, 6144); // persistent broker link (HiveMQ) — buffer sized for its TLS cert record
#endif
  g_mqtt.setServer(MQTT_HOST, MQTT_PORT);
  g_mqtt.setBufferSize(AQUAMON_MQTT_BUFFER);
  g_mqtt.setKeepAlive(30);
  g_mqtt.setCallback(onMqttMessage);
  Serial.printf("network: WiFi+MQTT enabled (broker %s:%d)\n", MQTT_HOST,
                MQTT_PORT);
  Serial.printf(
      "portal: secured device page on http://<device-ip>:%d (user '%s')\n",
      AQUAMON_PORTAL_PORT, PORTAL_USER);
#else
  Serial.println(
      "network: disabled (no secrets.h) — telemetry prints to serial");
#endif
}

void loop() {
  const uint32_t now = millis();
  g_mono.tick(
      now); // keep the 64-bit monotonic clock wrap-safe (called every loop)

  if (now - g_lastSampleMs >= AQUAMON_SAMPLE_INTERVAL_MS ||
      g_lastSampleMs == 0) {
    g_lastSampleMs = now;
    sampleOnce();
  }

#if AQUAMON_NET
  networkLoop(now);
#else
  if (now - g_lastReportMs >= AQUAMON_REPORT_INTERVAL_MS ||
      g_lastReportMs == 0) {
    g_lastReportMs = now;
    serialDrain();
  }
#endif
}
