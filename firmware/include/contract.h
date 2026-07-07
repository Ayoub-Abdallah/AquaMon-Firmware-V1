// AquaMon device ⇄ cloud contract — C++ mirror of packages/shared-types.
//
// The canonical contract is the zod schema in @aquamon/shared-types. This header restates the
// parts the firmware needs (topic builder + telemetry field names + schema version) so the
// embedded side stays in lock-step. Keep field names IDENTICAL to the zod schemas.
#pragma once

#include <Arduino.h>

namespace aquamon {

// Schema version — must equal SCHEMA_VERSION_CURRENT in shared-types/payloads.ts.
constexpr int kSchemaVersion = 1;

// Topic namespace: tenants/{orgId}/devices/{deviceId}/{channel}
inline String telemetryTopic(const String& orgId, const String& deviceId) {
  return "tenants/" + orgId + "/devices/" + deviceId + "/telemetry";
}
inline String statusTopic(const String& orgId, const String& deviceId) {
  return "tenants/" + orgId + "/devices/" + deviceId + "/status";
}
inline String eventsTopic(const String& orgId, const String& deviceId) {
  return "tenants/" + orgId + "/devices/" + deviceId + "/events";
}
inline String commandsTopic(const String& orgId, const String& deviceId) {
  return "tenants/" + orgId + "/devices/" + deviceId + "/commands";
}
inline String otaTopic(const String& orgId, const String& deviceId) {
  return "tenants/" + orgId + "/devices/" + deviceId + "/ota";
}
inline String otaAckTopic(const String& orgId, const String& deviceId) {
  return "tenants/" + orgId + "/devices/" + deviceId + "/ota/ack";
}

// Known metric keys used by the core package (see shared-types/metrics.ts).
namespace metric {
constexpr const char* kWaterLevelPercent = "water_level_percent";
constexpr const char* kWaterLevelDistanceMm = "water_level_distance_mm";
constexpr const char* kFlowRateLpm = "flow_rate_lpm";
constexpr const char* kPumpState = "pump_state";
constexpr const char* kSupplyVoltageV = "supply_voltage_v";
}  // namespace metric

}  // namespace aquamon
