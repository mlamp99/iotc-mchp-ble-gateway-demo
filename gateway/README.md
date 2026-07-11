# Generic BLE Gateway Demo

/IOTCONNECT demo for the Microchip SAMA7D65-Curiosity Kit that discovers, connects to, and manages multiple "iotcnode" BLE sensor nodes, forwarding their sensor data to /IOTCONNECT and routing cloud commands back to the nodes.

> [!IMPORTANT]
> Complete the [/IOTCONNECT quickstart guide for the Microchip SAMA7D65-Curiosity Kit](https://github.com/avnet-iotconnect/iotc-python-lite-sdk-demos/blob/main/microchip-sama7d65-curiosity/README.md) before proceeding.

## 1. Architecture

The gateway app (`src/app.py`) is a BLE central built on bleak plus the /IOTCONNECT Python Lite SDK:

- **Main thread**: the synchronous iotconnect-sdk-lite client — connection management, periodic telemetry publish, and C2D command callbacks.
- **BLE thread**: a dedicated asyncio event loop running bleak. It hosts one discovery task (continuous `BleakScanner` with a detection callback and a BLE controller watchdog) and one connection task per node (connect, subscribe to notifications, auto-reconnect with backoff).
- Sync code calls into the BLE loop with `asyncio.run_coroutine_threadsafe()`; node state is shared through a lock-protected store.

Nodes are identified by service UUID `0xCE01` or advertised name `iotcnode`. The node serial comes from manufacturer data (company ID `0xFFFF`, payload `[serial u8][click_presence u16 LE]`) or, as a fallback, the last octet of the public address pattern `A6:B5:C4:D3:BB:xx`.

Per node, the gateway subscribes to the sensor data characteristic (`0xCE02`), reassembles chunked TLV notifications into complete snapshots (a snapshot completes on the last-chunk flag; partial snapshots are discarded on a sequence gap), and writes the desired reporting interval to the config characteristic (`0xCE04`). LED commands are written to `0xCE03` (3 bytes r,g,b).

## 2. Hardware Setup

1. If the board has no built-in Bluetooth controller, use a USB Bluetooth adapter (the installer includes RTL8761BU firmware setup and a TP-Link UB500 bring-up flow).
2. Plug the adapter into a USB host port on the SAMA7D65-Curiosity Kit.
3. Power up one or more sensor nodes (see the [node firmware](../node/) for provisioning and click board setup).

## 3. Deploy Package

Build the package (or use a prebuilt `generic_ble_gw.zip`):

```bash
bash ./create-package.sh
```

Transfer it to the gateway:

```bash
scp generic_ble_gw.zip <GATEWAY_USER>@<GATEWAY_IP>:/opt/generic-ble/
```

On the gateway, extract and install:

```bash
mkdir -p /opt/generic-ble
cd /opt/generic-ble
python3 -m zipfile -e generic_ble_gw.zip .
bash ./install.sh
```

`install.sh` installs Python dependencies (iotconnect-sdk-lite, bleak), sets up Bluetooth firmware, and configures and starts `generic-ble-gateway.service` so the app auto-starts on boot. The service declares `Conflicts=beerboat-gateway.service`, so only one of the two BLE gateway demos runs at a time.

The app expects the /IOTCONNECT device credentials in its working directory (`/opt/generic-ble`):

- `iotcDeviceConfig.json`
- `device-cert.pem`
- `device-pkey.pem`

## 4. Set Up the Template

1. Import [generic_ble_gw-template.json](./generic_ble_gw-template.json) into /IOTCONNECT (template code `gblegw`).
2. Assign the imported template to your gateway device in the /IOTCONNECT UI.
3. Ensure your board is onboarded and online in /IOTCONNECT.

### Service Management

Check service status:

```bash
systemctl status generic-ble-gateway.service --no-pager
```

Restart service:

```bash
systemctl restart generic-ble-gateway.service
```

View service logs (follow):

```bash
journalctl -u generic-ble-gateway.service -f --no-pager
```

If no BLE controller is available, the app logs a clear runtime error (including whether the USB adapter is visible in `lsusb`) and keeps retrying controller discovery.

Stop service:

```bash
systemctl stop generic-ble-gateway.service
```

Remove service (stops first, then removes):

```bash
cd /opt/generic-ble
bash ./service-remove.sh
```

## 5. Telemetry

The app publishes telemetry every 5 seconds by default (cloud-adjustable via `set_reporting_interval`).

Because /IOTCONNECT templates require fixed attributes, the template defines four node slots (`node1`..`node4`) as OBJECT attributes. Active nodes (those with a complete snapshot within the last 60 seconds) are sorted by serial and mapped onto the slots in order; the `slot_map` string reports which serial occupies which slot. A node that stops sending data for 60 seconds is dropped from the slots.

| Field | Description |
|---|---|
| `node1`..`node4` | OBJECT per node slot; contains one child object per click board present in the node's latest snapshot (e.g. `board`, `temp_hum_14`, `air_quality_7`, ...) |
| `connected_nodes` | Number of currently connected BLE nodes |
| `node_serials` | Comma-separated serials of connected nodes |
| `slot_map` | Slot-to-serial mapping, e.g. `node1=14,node2=22` |

Example slot payload:

```json
"node1": {
  "board": { "temperature_c": 24.5, "led_state": 3 },
  "temp_hum_14": { "temperature_c": 24.1, "humidity_pct": 41.2 }
}
```

Click objects and their metrics:

| Click object | Metrics |
|---|---|
| `board` | `temperature_c`, `led_state` (bitmask: bit0=r, bit1=g, bit2=b) |
| `temp_hum_14` | `temperature_c`, `humidity_pct` |
| `altitude_2` | `pressure_mbar`, `temperature_c`, `altitude_m` |
| `altitude_4` | `pressure_hpa`, `temperature_c`, `altitude_m` |
| `ultra_low_press` | `pressure_pa`, `temperature_c` |
| `vav_press` | `pressure_pa`, `temperature_c` |
| `air_quality_7` | `co2eq_ppm`, `tvoc_ppb` |
| `t6713` | `co2_ppm` |
| `t9602` | `humidity_pct`, `temperature_c` |
| `pht` | `pressure_mbar`, `temperature_c`, `humidity_pct` |

## 6. Commands

| Command | Argument | Description |
|---|---|---|
| `set_led` | `<serial>,<r>,<g>,<b>` | Sets one node's RGB LED (0=off, nonzero=on per channel). Fails if the node is not connected. |
| `led_on` | optional `<serial>` | Turns LED fully on (255,255,255) on one node, or all connected nodes if no argument. |
| `led_off` | optional `<serial>` | Turns LED off (0,0,0) on one node, or all connected nodes. |
| `led_toggle` | optional `<serial>` | Toggles the tracked LED state per node (any channel on toggles to off). |
| `set_reporting_interval` | `<seconds>` or `<serial>,<seconds>` | Clamped to 1-3600 s. The `<seconds>` form sets BOTH the node notify interval (written to all connected nodes) and the gateway publish cadence. The `<serial>,<seconds>` form writes only that node's interval. |

Examples: `set_led` with `14,255,0,0`, `set_reporting_interval` with `10`.

## 7. Node BLE Contract

The node firmware (see [../node/](../node/)) implements:

- Advertised name `iotcnode`, 16-bit service UUID `0xCE01`, manufacturer data company ID `0xFFFF` with payload `[serial u8][click_presence_bitmap u16 LE]`
- Public BLE address `A6:B5:C4:D3:BB:xx` where `xx` is the serial
- GATT service `0xCE01` with characteristics:
  - `0xCE02` sensor data (READ + NOTIFY): chunked TLV notifications of at most 20 bytes — `seq u8`, `flags u8` (bit0=last chunk of snapshot, bit1=first chunk), then up to 4 records of 4 bytes each: `click_id u8`, `metric_id u8`, `int16 LE` scaled value
  - `0xCE03` LED (WRITE): 3 bytes `r,g,b`
  - `0xCE04` config (READ + WRITE): `u16 LE` reporting interval in seconds

For node provisioning (serial assignment, /IOTCONNECT-side node identity, click board configuration), refer to the node firmware documentation in [../node/](../node/).

## 8. Customize and Rebuild (Optional)

To modify the app before deploying, edit files in `src/` and rebuild:

```bash
bash ./create-package.sh
```

This regenerates:

- `generic_ble_gw.zip`
- `packages/generic_ble_gw.zip`
