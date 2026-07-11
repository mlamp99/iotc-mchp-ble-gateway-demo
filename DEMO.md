# Generic BLE Sensor Gateway — /IOTCONNECT Demo

**Wireless sensors to cloud dashboard in minutes — no sensor-specific code, no configuration files, no rewiring.**

This demo pairs a Linux edge gateway with battery-capable Bluetooth Low Energy (BLE)
sensor nodes. Plug any supported MikroE Click™ sensor into a node and it is
auto-detected, read, and streamed to an /IOTCONNECT dashboard — with live remote
control (RGB LED, reporting rate) flowing back from the cloud to the device.

---

## 1. Why this demo matters

| Theme | What the demo proves |
|---|---|
| **Zero-touch sensor onboarding** | Sensors are recognized automatically at power-up by an I²C probe. Swapping a temperature sensor for an air-quality sensor requires no firmware change, no config file, no cloud edit. |
| **True edge aggregation** | One gateway concentrates many wireless nodes. Nodes are found, connected, and re-connected automatically — walk a node out of range and back, and it reappears on the dashboard by itself. |
| **Bidirectional, not just telemetry** | Cloud commands travel /IOTCONNECT → MQTT → gateway → BLE GATT → hardware in about a second. The demo drives an RGB LED and re-tunes the sensor reporting rate live. |
| **Production patterns, demo scale** | Auto-reconnect with backoff, a Bluetooth-controller watchdog, systemd-managed services, certificate-based (X.509) device identity, and a template-driven data model — the same building blocks a production deployment uses. |
| **Low-power-ready architecture** | Nodes are BLE peripherals built on a wireless MCU designed for battery operation; the gateway does the heavy lifting (TLS, MQTT, buffering). |

**The elevator pitch:** *"Bring any sensor to the cloud by plugging it in. The node
figures out what it is, the gateway finds the node, and /IOTCONNECT turns it into a
dashboard with two-way control — all in the time it takes to power the boards on."*

---

## 2. What's in the demo

### Hardware

| Role | Part | Notes |
|---|---|---|
| Edge gateway | Microchip **SAMA7D65 Curiosity** kit (Linux) | Runs the gateway service; any Linux SBC with BlueZ works |
| BLE adapter | USB Bluetooth adapter (Realtek RTL8761BU class, e.g. Edimax BT-8500 / TP-Link UB500) | Plugged into the gateway's USB host port |
| Sensor node(s) | Microchip **WBZ451HPE Curiosity** board | BLE 5.0 wireless MCU, mikroBUS™ socket, RGB LED, onboard temperature sensor |
| Sensors | Any supported MikroE Click (see table below) | Plugs into the node's mikroBUS socket |

### Supported Click sensors (auto-detected)

| Click | Measures | Telemetry keys |
|---|---|---|
| Temp&Hum 14 | Temperature, humidity | `th14_temperature_c`, `th14_humidity_pct` |
| Altitude 2 | Barometric pressure, temperature | `alt2_pressure_mbar`, `alt2_temperature_c` |
| Altitude 4 | Barometric pressure, temperature | `alt4_pressure_hpa`, `alt4_temperature_c` |
| Ultra-Low Press | Differential pressure | `ulp_pressure_pa`, `ulp_temperature_c` |
| VAV Press | Differential pressure (HVAC) | `vav_pressure_pa`, `vav_temperature_c` |
| Air quality 7 | CO₂-equivalent, VOCs | `aq7_co2eq_ppm`, `aq7_tvoc_ppb` |
| T6713 | CO₂ | `t6713_co2_ppm` |
| T9602 | Temperature, humidity | `t9602_temperature_c`, `t9602_humidity_pct` |

Every node also reports its **onboard sensors** with no Click attached at all:
`board_temperature_c` (MCP9700A analog sensor) and `board_led_state` (live RGB state).

### Architecture

```
   MikroE Click sensors            WBZ451HPE node(s)                SAMA7D65 gateway               /IOTCONNECT
  ┌──────────────────┐    I²C    ┌────────────────────┐    BLE    ┌────────────────────┐   MQTT   ┌────────────┐
  │ temp / humidity  │ ────────▶ │ auto-detect probe  │  GATT     │ discovery + multi- │  (TLS,   │ dashboard  │
  │ pressure / CO₂ … │  probe @  │ periodic snapshots │ ────────▶ │ node connections   │  X.509)  │ rules      │
  └──────────────────┘   boot    │ GATT notify server │           │ TLV reassembly     │ ───────▶ │ commands   │
   onboard temp + RGB LED ──────▶│ LED & config chars │ ◀──────── │ command routing    │ ◀─────── │ history    │
                                 └────────────────────┘  writes   └────────────────────┘          └────────────┘
```

- **Node → gateway:** compact binary snapshots over BLE notifications (fits the
  smallest BLE payloads; a full sensor sweep is a handful of 20-byte chunks).
- **Gateway → node:** GATT writes for LED control and reporting interval.
- **Gateway → cloud:** one nested telemetry object per node slot (`node1`, `node2`),
  plus `connected_nodes`, `node_serials`, and a `slot_map` showing which physical
  node occupies which slot.

---

## 3. Five-minute demo script

A suggested flow when presenting live. Total time: about five minutes, half of it
just watching data arrive.

1. **Start with the dashboard** (nothing else on screen). Point out `node1` streaming
   `board_temperature_c` and Click readings, updating every 5 seconds.
2. **Hold your thumb on the Click sensor.** Temperature climbs, humidity spikes.
   *"That's a live wireless sensor — no wires between this board and the gateway,
   no gateway configuration that mentions this sensor."*
3. **Send `led_on` from the device's Commands tab.** The node's LED lights white
   within a second; `board_led_state` changes to `7` in telemetry on the next
   report. *"Same path in reverse — cloud to radio to silicon."*
4. **Send `set_led` with `<serial>,1,0,1`.** LED turns magenta. *"Individually
   addressable — with many nodes you pick which one."*
5. **Send `set_reporting_interval` with `1`.** Data starts arriving every second.
   *"Fleet tuning from the cloud — no site visit."*
6. **Pull the node's power, then restore it.** The slot empties, then the node
   reappears and streams again — nobody touched the gateway. *"That's the
   self-healing you need when these are installed in a ceiling."*
7. **The kicker — swap the Click sensor** (power the node off first). On power-up
   the node prints what it found, and the dashboard's new keys start filling in.
   *"New sensor, zero code, zero config."*

---

## 4. Cloud commands reference

Commands are sent from the device's **Commands** tab in /IOTCONNECT (or via the
/IOTCONNECT REST API for automation).

| Command | Argument | Effect |
|---|---|---|
| `led_on` | *(none, or serial)* | LED white on all nodes, or one node |
| `led_off` | *(none, or serial)* | LED off |
| `led_toggle` | *(none, or serial)* | Toggle last LED state |
| `set_led` | `serial,r,g,b` — e.g. `20,1,0,1` | Per-channel RGB (non-zero = on → 8 colors) |
| `set_reporting_interval` | `seconds` or `serial,seconds` | Sensor/publish cadence, 1–3600 s |

Every command is acknowledged back to /IOTCONNECT with success/failure and a
human-readable message (visible in the command history), e.g. a helpful
`node18 is not connected` if the wrong serial is used.

`board_led_state` in telemetry confirms the physical result: bit 0 = red,
bit 1 = green, bit 2 = blue (so white = 7, magenta = 5, off = 0).

---

## 5. Setup walk-through

### 5.1 Flash and provision a node (once per node)

1. Build `node/firmware/ble_node.X` with MPLAB X (XC32 compiler, PIC32CX-BZ device
   pack), or use a prebuilt hex, and program the WBZ451HPE via its onboard
   debugger.
2. Open the node's USB serial console (115200 8N1) and assign a unique serial:

   ```
   CMD> SET ADDRESS=20
   ADDRESS set, REBOOT needed!!
   CMD> REBOOT
   ```

   The serial (0–254) is stored in nonvolatile memory and becomes the node's
   identity: its BLE address ends in the serial, and the cloud addresses it by
   this number. The console also offers `GET SENSORS` (live readings + which
   Clicks were detected), `SET LED=R,G,B`, and `SET INTERVAL=N`.

3. Plug a supported Click into the mikroBUS socket **before power-up** — detection
   runs at boot (power-cycle after changing sensors). The boot log lists each
   supported Click as `RECOGNIZED` or `absent`.

### 5.2 Deploy the gateway (once)

On the Linux gateway (as root):

```sh
mkdir -p /opt/generic-ble && cd /opt/generic-ble
# copy generic_ble_gw.zip here, then:
python3 -m zipfile -e generic_ble_gw.zip .
bash ./install.sh          # installs Python deps, BT firmware, systemd service
```

`install.sh` sets up `generic-ble-gateway.service` to start on boot, restart on
failure, and keep retrying if the Bluetooth adapter or network is missing.

### 5.3 Onboard to /IOTCONNECT (once)

1. **Import the template** `generic_ble_gw-template.json` (Devices → Templates).
   It defines the node slots, all sensor attributes, and the five commands.
2. **Create a device** with the template, using certificate authentication;
   download the generated certificate bundle.
3. Place three files in `/opt/generic-ble` on the gateway: the device certificate
   (`device-cert.pem`), private key (`device-pkey.pem`), and the device's
   `iotcDeviceConfig.json` (from the onboarding flow).
4. `systemctl restart generic-ble-gateway` — the gateway connects, discovers
   nodes, and telemetry appears on the dashboard within seconds.

No per-sensor or per-node cloud configuration is ever needed after this point —
new nodes and new sensors flow through the existing template.

---

## 6. How it works (technical highlights)

- **Auto-detection:** at boot the node probes the mikroBUS I²C bus against a
  registry of known sensor addresses; each ACK marks a Click present. Readings use
  proven per-sensor conversion routines (ported from Microchip/Avnet references).
- **Efficient BLE payloads:** sensor snapshots are encoded as 4-byte records
  (sensor id, metric id, scaled 16-bit value) and chunked into ≤20-byte
  notifications — compatible with the default BLE ATT payload, no MTU negotiation
  required.
- **Multi-node scaling:** the gateway maintains one connection task per node with
  exponential-backoff reconnect. Nodes map deterministically onto dashboard slots
  (`node1`, `node2`, …) with `slot_map` documenting the assignment; stale nodes age
  out after 60 s.
- **Robust radio handling:** a watchdog verifies the Bluetooth controller is
  present and powered, recovering automatically from adapter re-enumeration; BLE
  connection attempts are serialized against scanning (a BlueZ requirement).
- **Security:** the device authenticates to /IOTCONNECT with an X.509 certificate
  over TLS; no shared secrets on the wire. BLE nodes are identified by a
  provisioned address scheme, and all cloud commands are acknowledged and audited
  in the /IOTCONNECT command history.
- **Serviceability:** both node and gateway expose human consoles (UART CLI on the
  node, `journalctl` on the gateway) that narrate discovery, connection, and every
  command — invaluable during installation.

---

## 7. Extending the demo

| Want to… | Do this |
|---|---|
| Add another sensor type | Add its I²C address + read routine to the node's Click registry, and its keys to the template — everything else is automatic |
| Add more nodes | Flash another WBZ451HPE, give it a unique `SET ADDRESS`; the gateway picks it up. Add `node3`/`node4` objects to the template as needed |
| Multiple Clicks per node | Use a mikroBUS Shuttle expander — Clicks with distinct I²C addresses can share the bus |
| Different gateway hardware | The gateway app is a single portable Python file (bleak + /IOTCONNECT Python Lite SDK); any Linux with BlueZ works |
| Alerting / rules / integrations | All standard /IOTCONNECT platform features apply — rules on any attribute, notifications, dashboards, REST APIs, and cloud-to-cloud forwarding |

---

## 8. Quick troubleshooting

| Symptom | Cause / fix |
|---|---|
| Click not detected | Detection runs at boot — power-cycle the node after inserting a Click. Check the boot log on the node console. |
| `set_led` "not connected" ack | First argument must be the node's **serial** (the number set with `SET ADDRESS`, also shown in `node_serials` telemetry). |
| Node missing from dashboard | Check `connected_nodes`/`slot_map`; the gateway reconnects automatically within ~30 s of a node rebooting. |
| No BLE at the gateway | `journalctl -u generic-ble-gateway -f` — the watchdog logs a clear message if the USB Bluetooth adapter is missing or powered off. |
| LED command "works" but no light | Verify with `board_led_state` in telemetry; if it changes, the command path is fine — check you're watching the right node. |

---

*Demo stack: Microchip WBZ451HPE (BLE node firmware, MPLAB X / XC32),
Microchip SAMA7D65 (Linux gateway, Python + bleak + /IOTCONNECT Python Lite SDK),
Avnet /IOTCONNECT (AWS). All sources included in this repository: `node/` for the
firmware, `gateway/` for the gateway app, deployment scripts, and device template.*
