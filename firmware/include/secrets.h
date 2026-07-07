// AquaMon device credentials — Ayoub's ESP8266 (gitignored, do not commit).
#pragma once

// Cloud identity is NOT baked in — the controller announces itself and gets its
// identity from the client's approval (device-first flow), then remembers it in
// flash. Leave these commented out.
//   #define AQUAMON_ORG_ID    "…"
//   #define AQUAMON_DEVICE_ID "…"

// WiFi (2.4 GHz)
#define WIFI_SSID "ZTE_2.4G_CRkE3E"
#define WIFI_PASSWORD "CTGcmppM"

// ── Cloud MQTT broker: HiveMQ Cloud (TLS + username/password REQUIRED)
// ──────────── Create the credentials in the HiveMQ console → Access Management
// → add a username + password, then paste them below. (Same creds go into the
// API's MQTT_URL on Render.)
#define MQTT_HOST "530c275ac4aa4cb691b8a9cd2d903005.s1.eu.hivemq.cloud"
#define MQTT_PORT 8883
#define MQTT_USERNAME "aquamon"
#define MQTT_PASSWORD "ayoub21300+"
#define AQUAMON_TLS 1 // TLS for both the broker (8883) and the API (443)

// ── Cloud API: Render (HTTPS) — device-first provisioning + clock
// ────────────────
#define AQUAMON_API_HOST "aquamon-35du.onrender.com"
#define AQUAMON_API_PORT 443

// On-device technician portal (http://<board-ip>/ — static login for AquaMon
// staff).
#define PORTAL_USER "admin"
#define PORTAL_PASS "aquamon-demo"
