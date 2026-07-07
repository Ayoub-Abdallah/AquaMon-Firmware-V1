# AquaMon ESP8266 Demo — full platform test with **no sensors**

This guide runs the **complete production firmware** on a bare ESP8266 (NodeMCU) with a small
electric motor standing in for the fill pump. There is no level sensor: the build flag
`-DAQUAMON_SENSOR_SIM` swaps in a **simulated water level** — it *rises while your motor runs and
drains while it doesn't* (plus a little noise) — so every real subsystem is exercised end-to-end:

| You will see | Where |
|---|---|
| WiFi + MQTT connect, **clock synchronization** (NTP) | serial |
| Device flips **online**, bound to a client's tank | dashboard + serial |
| Live water-level values streaming, **chart drawing in real time** | dashboard |
| **New thresholds arriving** from the app and being stored on the MCU | serial |
| Motor **starts automatically** below the minimum threshold | motor + serial + dashboard |
| Motor **stops automatically** at the "tank full" threshold | motor + serial + dashboard |
| **Manual on/off** from the dashboard (operators can too) | motor + serial |
| Offline **store-and-forward + back-fill** after a WiFi cut | serial + chart gap fills |
| Secured on-device **technician portal** | browser at the MCU's IP |

The motor is driven **for real** on pin D1 — only the water level is simulated.

---

## 1. What you need

- ESP8266 board (NodeMCU v2/v3, Wemos D1 mini — anything PlatformIO's `nodemcuv2` covers)
- Small DC motor + **driver** (relay module, MOSFET, or NPN transistor — see wiring below)
- Micro-USB cable; CH340/CP210x USB driver installed
- [PlatformIO CLI](https://platformio.org/install/cli) (`pio --version`) or the VSCode extension
- The AquaMon stack running on your PC (next step)
- Your PC and the ESP8266 on the **same WiFi network** (phone hotspot works great)

## 2. Start the platform and expose it on your LAN

The MCU talks **MQTT** to the EMQX broker; the dashboard talks HTTP to the API. Both run on your
PC, so the MCU needs your PC's **LAN IP** instead of `localhost`.

**a. Find your LAN IP** (write it down, e.g. `192.168.1.42`):

```bash
# Linux
ip -4 addr show | grep -oP '(?<=inet\s)192\.\d+\.\d+\.\d+|(?<=inet\s)10\.\d+\.\d+\.\d+'
# Windows: ipconfig   → "IPv4 Address"
# macOS:  ipconfig getifaddr en0
```

**b. Infrastructure** (TimescaleDB + EMQX; EMQX already listens on `0.0.0.0:1883`, so it is
LAN-reachable out of the box):

```bash
cd infra && docker compose -f docker-compose.dev.yml up -d timescaledb emqx
```

**c. API** — set `MQTT_PUBLIC_URL` to your LAN IP so device registration hands out a broker
address the MCU can actually reach:

```bash
pnpm --filter @aquamon/api build
cd apps/api && \
DATABASE_URL=postgres://aquamon_app:aquamon_app@localhost:5434/aquamon \
MQTT_URL=mqtt://localhost:1883 \
MQTT_PUBLIC_URL=mqtt://<YOUR_LAN_IP>:1883 \
JWT_SECRET=dev-only-insecure-secret-change-me \
PORT=3000 REQUIRE_INFRA_AT_BOOT=false \
node dist/main.js
```

**d. Web app** — `--host` exposes the dashboard on the LAN too (open it from your phone!):

```bash
pnpm --filter @aquamon/web dev -- --host
# → http://<YOUR_LAN_IP>:5173  (and http://localhost:5173 on the PC)
```

> **Firewall note:** if the MCU can't connect, allow inbound TCP **1883** (MQTT) — and **5173**
> if you want the dashboard from other devices. E.g. Linux: `sudo ufw allow 1883/tcp`.

## 3. Create the tank and register the controller (in the app)

1. Open `http://localhost:5173`, sign in as the client — e.g. `admin@demo.io` / `demo12345`.
2. **Reservoirs → Add reservoir**: name it (e.g. *Demo Tank*), set a capacity (e.g. `1000` L),
   pin a location, **Create**. This is the "client's tank" the MCU will be connected to.
3. **Devices → Register device**: pick *Demo Tank*, enter your controller's serial
   (e.g. `ESP8266-DEMO-01`), register.
4. The app shows **one-time provisioning material** — copy these two values:
   - `orgId` — your tenant's UUID
   - `deviceId` — the controller's UUID (**must be this UUID**, not the serial: telemetry is
     matched to the tank through it)

The device will sit as *provisioning* until the board first connects, then flip **online** —
that's the live connection test you'll watch.

## 4. Wire the motor

**Never drive a motor straight from a GPIO** — it sources a few mA only. Use a relay module or a
transistor/MOSFET stage:

```
Relay module (easiest):                MOSFET / transistor (small motors):

 NodeMCU D1  ──────  IN                 NodeMCU D1 ──[220Ω]── Gate/Base
 NodeMCU 3V3 ──────  VCC                Motor(−) ── Drain/Collector
 NodeMCU GND ──────  GND                Motor(+) ── +motor supply (3–6 V)
 Motor + its supply on relay NO/COM     Source/Emitter ── GND (COMMON with NodeMCU GND!)
                                        Flyback diode across the motor (stripe → +)
```

- **D1 = GPIO5**, the demo's pump pin (`AQUAMON_PUMP_PIN=5`, active-high).
- Power the motor from its **own supply** (or the NodeMCU's `VIN`/USB 5 V for a tiny motor via
  a driver) — never from the 3V3 pin.
- Grounds must be **common**.
- No motor handy? A LED + resistor on D1 shows the pump state just as well.

## 5. Configure the firmware — `firmware/secrets.h`

Create `firmware/secrets.h` (gitignored) with **your** values:

```cpp
#pragma once

// From step 3 (provisioning material) — the UUIDs, not the serial:
#define AQUAMON_ORG_ID    "0dfdfe62-2367-4ee8-ac6c-6bf3498a6175"
#define AQUAMON_DEVICE_ID "002b1743-a766-472b-b4b5-98b5fccbd886"

// Your WiFi (2.4 GHz — the ESP8266 has no 5 GHz):
#define WIFI_SSID     "your-ssid"
#define WIFI_PASSWORD "your-password"

// Your PC's LAN IP from step 2a — THIS is how the MCU finds the platform:
#define MQTT_HOST "192.168.1.42"
#define MQTT_PORT 1883

// Shown on the on-device portal (the controller ID itself is AUTO-GENERATED from the
// chip — e.g. "AQM-3F2A9C" — and printed on serial + the portal page):
#define AQUAMON_RESERVOIR_NAME "Demo Tank"
#define PORTAL_USER "admin"
#define PORTAL_PASS "change-me"
```

## 6. Build, flash, watch

```bash
cd firmware
pio run -e esp8266-demo -t upload        # build + flash (board on USB)
pio device monitor -b 115200             # open the serial monitor
```

## 7. What you'll see on serial — annotated

```
AquaMon edge controller booting...
=== DEMO MODE: simulated water level (no sensor attached) ===
=== the motor on the pump pin IS driven for real          ===
firmware version: 0.1.0
sensor: Simulated level (demo — no sensor attached)
buffer capacity: 240 samples
pump: mode=auto on<20% off>=95% (pin 5)          ← autonomy defaults, before any sync
network: WiFi+MQTT enabled (broker 192.168.1.42:1883)
[sample] level=54.8% dist=822mm buffered=1       ← sampling starts BEFORE any connection
[net] connecting WiFi SSID=your-ssid
[net] connecting MQTT...
[net] MQTT connected                              ← connected to the platform
[net] clock synced: epoch=... offset=...ms        ← SYNCHRONIZATION (NTP) happened
[net] flushed 2 samples; 0 remaining              ← pre-connection samples back-filled
```

In the app the device flips **provisioning → online** and *Demo Tank*'s chart starts moving —
those are the simulated readings arriving in real time (a point every 6 s).

**Set thresholds from the dashboard** (tank page → *Fill pump* → *Regulation settings*, e.g.
auto, ON below `30`, OFF at `80` → *Save & sync to controller*):

```
[pump] config stored: mode=auto on<30% off>=80%   ← NEW THRESHOLD SET, stored on the MCU
```

**Watch the autonomy** — the level drains ~0.6 %/sample; when it crosses 30 %:

```
[pump] ON — auto: level low                       ← MOTOR STARTS AUTOMATICALLY
[sample] level=31.9% ... [sample] level=64.2% ... ← filling
[pump] OFF — auto: tank full                      ← stops itself at 80 %
```

The dashboard pump card mirrors it live: *Running — auto-filling* → *Stopped automatically —
tank full*.

**Manual control** — press *Turn on* / *Turn off* on the pump card (works for operator
accounts too):

```
[pump] ON — manual: remote command                ← your motor spins on demand
```

**Offline resilience** — kill the WiFi (turn off the hotspot) for a minute:

```
[net] WiFi lost — buffering locally
[sample] level=71.3% ... buffered=14              ← still sampling, still regulating
[pump] OFF — auto: tank full                      ← autonomy needs NO cloud
```

Turn WiFi back on:

```
[net] MQTT connected
[net] flushed 10 samples; 4 remaining             ← BACK-FILL: the chart gap fills with
[net] flushed 4 samples; 0 remaining                the real measurement times
```

## 8. The on-device portal

Served **the moment the board has power + WiFi**, on **two ports** so a busy/blocked port never
locks you out: `http://<mcu-ip>/` **and** `http://<mcu-ip>:8080/`. The boot log prints the exact
URL (or check your router). Sign in with `PORTAL_USER`/`PORTAL_PASS`:

- the **Controller ID** (auto-generated, unique per chip) to register it in AquaMon,
- live level + sensor status, refreshed every 2.5 s from the device itself,
- **Turn ON / Turn OFF buttons that drive the pump directly** (switches to manual mode),
- pump mode + thresholds, WiFi signal, buffered-readings count.

## 9. Troubleshooting

| Symptom | Fix |
|---|---|
| `MQTT connect failed rc=-2` loops | Wrong `MQTT_HOST`, or firewall blocking 1883, or PC and MCU on different networks |
| WiFi never connects | ESP8266 is **2.4 GHz only**; check SSID/password; hotspots with "AP isolation" block LAN traffic |
| Device stays *provisioning* in the app | `AQUAMON_DEVICE_ID`/`AQUAMON_ORG_ID` are not the UUIDs from registration |
| Chart doesn't move | API not running, or API started without `MQTT_URL`; check `apps/api` logs |
| Motor never spins but serial says `[pump] ON` | Wiring: driver input not on **D1/GPIO5**, missing common ground, or motor supply absent |
| Upload fails | Hold `FLASH` on boot on some clones; check the USB driver + `--upload-port` |
| Thresholds don't reach the MCU | The reservoir in the app must be the one this device is registered to |

## 10. What's different from production?

Only two things: the sensor is simulated (`SimulatedLevelSensor.h` — remove the
`-DAQUAMON_SENSOR_SIM` flag and wire a JSN-SR04T to go real), and the intervals are faster so
the demo is lively. Everything else — contract, buffering, back-fill, NTP, commands, autonomy,
portal — is the exact production code. On ESP8266 the pump config persists in RAM (survives
disconnects, not reboots); on ESP32 it also persists reboots via NVS flash.
