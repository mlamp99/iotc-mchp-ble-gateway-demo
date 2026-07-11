# iotc-mchp-ble-gateway-demo

A generic **BLE sensor gateway** demo for Avnet **/IOTCONNECT** on Microchip hardware:
a Linux edge gateway (SAMA7D65 Curiosity) that discovers and manages wireless
sensor nodes (WBZ451HPE Curiosity), with **auto-detected MikroE Click™ sensors**,
live telemetry, and cloud-to-device control (RGB LED, reporting rate).

**➡ Start with [DEMO.md](DEMO.md)** — the full walk-through: value proposition,
five-minute presenter script, architecture, command reference, setup, and
troubleshooting.

## Repository layout

| Path | Contents |
|---|---|
| [`DEMO.md`](DEMO.md) | Customer-facing demo guide and walk-through |
| [`node/firmware/`](node/firmware/) | WBZ451HPE BLE sensor node firmware (MPLAB X project, XC32) — Click auto-detect, GATT sensor service, UART provisioning CLI |
| [`node/firmware/hex/ble_node.hex`](node/firmware/hex/) | Prebuilt firmware image (program via MPLAB IPE, onboard PKoB4 debugger) |
| [`gateway/`](gateway/) | Linux gateway app (Python: bleak + /IOTCONNECT Python Lite SDK), deployment scripts, systemd service |
| [`gateway/generic_ble_gw-template.json`](gateway/generic_ble_gw-template.json) | /IOTCONNECT device template (attributes + commands) |

## Quick start

1. **Node** — flash `node/firmware/hex/ble_node.hex` to a WBZ451HPE Curiosity,
   then on its USB serial console (115200): `SET ADDRESS=<serial>` + `REBOOT`.
   Plug any supported Click into the mikroBUS socket before power-up.
2. **Gateway** — deploy `gateway/` to a Linux host with a Bluetooth adapter
   (see [gateway/README.md](gateway/README.md)); import the template into
   /IOTCONNECT, create a certificate-authenticated device, drop the device
   config + certs into `/opt/generic-ble`, and start the service.
3. Watch telemetry arrive under `node1` on the dashboard, and drive the node's
   RGB LED from the cloud with `set_led <serial>,r,g,b`.

Details, supported sensors, and the full presenter script: **[DEMO.md](DEMO.md)**.

## License

MIT (see SPDX headers in sources). Portions derived from Microchip and
Avnet /IOTCONNECT reference examples.
