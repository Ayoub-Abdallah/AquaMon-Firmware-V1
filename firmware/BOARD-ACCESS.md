# Board access — find the IP, open the portal, read the ID, register it

Everything you need to (1) see your ESP8266's **IP** and open its **web portal**, (2) read its
**Controller ID**, and (3) connect it to a client's tank in AquaMon.

> **The one tool that shows all of it: the serial monitor** (USB cable). It prints the Controller
> ID at every boot — even with no WiFi — and the IP the instant WiFi connects. Start there.

---

## 0. Prerequisites (once)

- Board plugged into the PC by USB (it shows up as `/dev/ttyUSB0` on Linux).
- The platform running: **`~/AquaMon/start.sh`**
  → Dashboard on `http://localhost:5173` and `http://192.168.1.10:5173` (your phone).
- Firmware already flashed. To (re)flash:
  ```bash
  cd ~/AquaMon/firmware
  ~/.local/bin/pio run -e esp8266-demo -t upload --upload-port /dev/ttyUSB0
  ```

---

## 1. Open the serial monitor (the master view)

```bash
cd ~/AquaMon/firmware
~/.local/bin/pio device monitor -e esp8266-demo --port /dev/ttyUSB0
```
*(exit with `Ctrl+C`. If it says the port is busy, close any other monitor / upload first.)*

Press the board's **RST** button (or re-plug it) so you see the boot from the top. You'll get:

```
AquaMon edge controller booting...
=== DEMO MODE: simulated water level (no sensor attached) ===
controller id: AQM-XXXXXX   (register this ID in AquaMon)   ← ★ YOUR BOARD ID
firmware version: 0.1.0
...
[net] connecting WiFi SSID=ZTE_2.4G_CRkE3E
[net] WiFi connected — IP 192.168.1.57                       ← ★ YOUR BOARD IP
[net] device portal: http://192.168.1.57/  (or http://192.168.1.57:8080/)  user 'admin'
[net] MQTT connected
```

Two starred lines are everything you need: the **ID** and the **IP**.

> Not seeing `WiFi connected`? The line just keeps retrying → jump to **§5 Troubleshooting**.
> The Controller ID prints regardless, so you can still read it here without WiFi.

---

## 2. Find the board's IP (3 ways, easiest first)

| Method | How |
|---|---|
| **Serial monitor** (best) | The `[net] WiFi connected — IP …` line above. Always correct. |
| **Router admin page** | Open your ZTE router (usually `http://192.168.1.1`) → *Connected Devices / DHCP list* → look for the host (Espressif). |
| **Network scan** (from the PC) | `for i in $(seq 2 254); do ping -c1 -W1 192.168.1.$i >/dev/null & done; wait; ip neigh \| grep REACHABLE` — the new address that appears is the board. |

The board only has an IP **after** it joins WiFi. No IP = it hasn't connected yet (see §5).

---

## 3. Open the portal (the web page on the board)

The controller serves its page on **two ports** (in case one is blocked):

- `http://<board-ip>/`
- `http://<board-ip>:8080/`

Example: `http://192.168.1.57/`

**Login (browser popup):**
- user: **`admin`**
- password: **`aquamon-demo`**  *(this is `PORTAL_PASS` in `firmware/secrets.h` — change it if you like)*

> ⚠️ Don't open `http://192.168.1.10` — that's **your PC's nginx**, not the board. The board is a
> *different* IP (e.g. `192.168.1.57`).
>
> `firmware/portal/preview.html` is only a **design mockup** on the PC — not the live page. The
> real, live page is served **by the board** at its own IP.

On the page you'll see: the **Controller ID** (big blue banner), live water level, WiFi/signal,
and **Turn ON / Turn OFF** buttons that drive the pump (LED/motor) directly.

---

## 4. Connect the board to a client's tank in AquaMon

### The easy way — device-first (recommended)
No dashboard pre-registration, no reflashing. On the board's portal page you'll see a
**"Connect to AquaMon"** panel (it shows until the controller is linked):

1. Enter the **client's AquaMon email** and click **Connect**. The controller announces itself to
   AquaMon and the panel switches to *"Waiting for the client to approve…"*.
2. The client signs in to the dashboard and sees **Devices → "Devices requesting connection"** (a
   red badge on the Devices nav item). They click **Approve** — optionally assigning it to a tank.
3. The controller detects the approval automatically, receives its identity, and goes **online** —
   no reflash. It remembers this across reboots (stored in flash).

To re-point a controller at a different account, clear its stored identity (re-flash, or a fresh
board) and repeat.

### The manual way — dashboard-first (also supported)

1. Read the **Controller ID** — from the serial monitor (`controller id: AQM-XXXXXX`) **or** the
   blue banner at the top of the portal page. It's unique to this chip and never changes.
2. In the dashboard (`http://localhost:5173`), sign in as the client
   (e.g. `admin@demo.io` / `demo12345`).
3. **Reservoirs → Add reservoir** — create the client's tank (name, capacity, pin it on the map),
   **Create**. *(Skip if the tank already exists.)*
4. **Devices → Register device** — choose that tank, paste the **Controller ID** as the serial,
   **Register**.
5. The app shows one-time **provisioning material** — copy the `orgId` and `deviceId` (UUIDs).
6. Put those two UUIDs in `firmware/secrets.h`, then re-flash (§0):
   ```cpp
   #define AQUAMON_ORG_ID    "…the orgId…"
   #define AQUAMON_DEVICE_ID "…the deviceId…"
   ```
7. On the next boot the device flips **provisioning → online** and the tank's chart starts moving.

> Why the re-flash: the Controller ID is what a human reads to identify the unit; the `deviceId`
> UUID is what telemetry is *matched* on. Registration mints that UUID, so the board must carry it.
> (In a factory flow you'd pre-provision the UUID once and print the ID on a label — this manual
> loop is just for the bench.)

**Your current board** is already set to `My Tank` (serial `ESP-123789`,
device `16e39837-…`) — so once it connects to WiFi, *My Tank* will go online with no further steps.

---

## 5. Troubleshooting — "it never gets an IP / stays provisioning"

Right now the board is flashed correctly but **not joining the WiFi**. Read the serial monitor
(§1) — the symptom tells you which cause:

| Serial shows | Cause | Fix |
|---|---|---|
| repeats `connecting WiFi …`, resets, gibberish | **Brown-out** (most common) — WiFi's ~300 mA spike resets a board on a weak USB port | Use a **good cable + powered USB port**; **disconnect the motor** and test with just an **LED**; power the motor from its own supply, never 3V3 |
| `connecting WiFi …` forever, no reset | Wrong SSID/password, or 5 GHz, or router **AP-isolation** | ESP8266 is **2.4 GHz only**; re-check `WIFI_SSID`/`WIFI_PASSWORD` in `secrets.h`; disable client isolation on the ZTE router |
| nothing at all on serial | Board didn't restart / port wrong | Tap **RST**, re-plug USB, confirm `--port /dev/ttyUSB0` |
| `WiFi connected` but `MQTT connect failed rc=-2` | Can't reach the broker | `MQTT_HOST` must be the PC's LAN IP `192.168.1.10`; PC and board on the **same** WiFi; allow TCP **1883** through the PC firewall |

**Fastest path to first success:** LED instead of motor + a known-good USB cable/port. That removes
the brown-out variable, the board joins WiFi, and you get the IP + ID immediately.

---

## Quick reference

| Thing | Value |
|---|---|
| Serial monitor | `~/.local/bin/pio device monitor -e esp8266-demo --port /dev/ttyUSB0` |
| Re-flash | `~/.local/bin/pio run -e esp8266-demo -t upload --upload-port /dev/ttyUSB0` |
| Board portal | `http://<board-ip>/` or `http://<board-ip>:8080/` |
| Portal login | `admin` / `aquamon-demo` |
| Dashboard | `http://localhost:5173` (PC) · `http://192.168.1.10:5173` (phone) |
| Dashboard login | `admin@demo.io` / `demo12345` |
| Config file | `firmware/secrets.h` |
| Pump pin | D1 (GPIO5) — LED or relay/MOSFET |
