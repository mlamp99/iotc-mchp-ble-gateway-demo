# SPDX-License-Identifier: MIT
# Copyright (C) 2026 Avnet
#
# Generic BLE-to-/IOTCONNECT gateway.
#
# A BLE central (bleak) that discovers, connects to, and manages multiple
# "iotcnode" sensor nodes, forwarding their sensor snapshots to /IOTCONNECT
# and routing cloud commands (LED control, reporting interval) back to the
# nodes over GATT.
#
# Threading model:
# - iotconnect-sdk-lite is synchronous/threaded, so the /IOTCONNECT client and
#   the periodic telemetry loop run on the main thread.
# - bleak is asyncio-based, so all BLE work (scanning, connections, GATT I/O)
#   runs on a dedicated event loop in a background thread.
# - Sync code (command callbacks, telemetry loop) talks to the BLE loop via
#   asyncio.run_coroutine_threadsafe() and reads node state through a
#   threading.Lock protected store.

import json
import struct
import sys
import threading
import time
import asyncio
import shutil
import subprocess
from datetime import datetime, timezone
from pathlib import Path
from typing import Optional, Tuple, List, Dict, Set

try:
    from bleak import BleakClient, BleakScanner
except Exception:
    BleakClient = None
    BleakScanner = None

from avnet.iotconnect.sdk.lite import C2dCommand, Callbacks, Client, DeviceConfig, DeviceConfigError
from avnet.iotconnect.sdk.sdklib.mqtt import C2dAck


client: Optional[Client] = None
CONFIG_DIR = Path.cwd()
telemetry_interval_secs = 5.0  # cloud publish interval; adjustable via set_reporting_interval
node_report_interval_secs = 5  # desired node notify interval written to 0xCE04
next_periodic_telemetry_at = 0.0
last_error = ""
last_command_status = ""

# ---------------------------------------------------------------------------
# Node BLE contract (implemented by the node firmware)
# ---------------------------------------------------------------------------
NODE_NAME = "iotcnode"
NODE_ADDR_PREFIX = "A6:B5:C4:D3:BB"  # last octet is the node serial
MFG_COMPANY_ID = 0xFFFF  # manufacturer data payload: [serial u8][click_presence u16 LE]
NODE_SERVICE_UUID = "0000ce01-0000-1000-8000-00805f9b34fb"
SENSOR_DATA_CHAR_UUID = "0000ce02-0000-1000-8000-00805f9b34fb"  # READ + NOTIFY, chunked TLV
LED_CHAR_UUID = "0000ce03-0000-1000-8000-00805f9b34fb"  # WRITE, 3 bytes r,g,b
CONFIG_CHAR_UUID = "0000ce04-0000-1000-8000-00805f9b34fb"  # READ + WRITE, u16 LE seconds

# Chunk header: byte0=seq u8, byte1=flags (bit0=last chunk, bit1=first chunk)
CHUNK_FLAG_LAST = 0x01
CHUNK_FLAG_FIRST = 0x02
RECORD_SIZE = 4  # click_id u8, metric_id u8, int16 LE scaled value

# click_id -> telemetry object name
CLICK_NAMES = {
    0: "th14",
    1: "alt2",
    2: "alt4",
    3: "ulp",
    4: "vav",
    5: "aq7",
    6: "t6713",
    7: "t9602",
    8: "pht",
    15: "board",
}

# metric_id -> (telemetry key, descale factor); value = int16 / factor
METRIC_DEFS = {
    0: ("temperature_c", 100),
    1: ("humidity_pct", 100),
    2: ("pressure_mbar", 10),
    3: ("pressure_pa", 10),
    4: ("pressure_hpa", 10),
    5: ("altitude_m", 10),
    6: ("co2eq_ppm", 1),
    7: ("tvoc_ppb", 1),
    8: ("co2_ppm", 1),
    9: ("led_state", 1),  # bitmask: bit0=r, bit1=g, bit2=b
}

NODE_SLOT_COUNT = 2  # template defines fixed OBJECT attributes node1..node2
NODE_STALE_SECS = 60.0  # drop a node from telemetry after this long without data
MIN_REPORT_INTERVAL_SECS = 1
MAX_REPORT_INTERVAL_SECS = 3600
BLE_WRITE_TIMEOUT_SECS = 10.0
RECONNECT_BACKOFF_INITIAL_SECS = 2.0
RECONNECT_BACKOFF_MAX_SECS = 30.0

# ---------------------------------------------------------------------------
# BLE controller watchdog state (same pattern as the beerboat gateway)
# ---------------------------------------------------------------------------
ble_adapter = ""
ble_controller_check_interval_secs = 10.0
ble_last_controller_check_at = 0.0
ble_controller_present = False
last_logged_ble_error = ""
ble_last_error = ""

# ---------------------------------------------------------------------------
# Node store, shared between the BLE thread and the main/command threads
# ---------------------------------------------------------------------------


class NodeState:
    """Latest known state of one sensor node, protected by nodes_lock."""

    def __init__(self, serial: int, address: str):
        self.serial = serial
        self.address = address
        self.connected = False
        self.client = None  # BleakClient while connected (BLE loop owns GATT I/O)
        self.last_snapshot: Optional[dict] = None  # flat {click_metric: value}
        self.last_snapshot_at = 0.0  # time.monotonic() of last complete snapshot
        self.led_rgb = (0, 0, 0)  # tracked LED state for led_toggle
        # TLV chunk reassembly state; None means "waiting for a first chunk"
        self.chunk_records: Optional[bytearray] = None
        self.chunk_next_seq = 0


nodes: Dict[int, NodeState] = {}
nodes_lock = threading.Lock()
# BlueZ cannot connect while discovery is active on the same adapter, so
# connections are serialized and the scanner is paused around each attempt.
connect_lock = asyncio.Lock()
active_scanner = None  # the running BleakScanner, owned by discovery_task
node_tasks: Dict[int, "asyncio.Task"] = {}  # accessed only from the BLE loop
ble_loop: Optional[asyncio.AbstractEventLoop] = None
last_fresh_serials: Set[int] = set()


def now_utc_iso() -> str:
    return datetime.now(timezone.utc).isoformat()


def normalize_mac(address: str) -> str:
    return address.strip().upper().replace("-", ":")


# ---------------------------------------------------------------------------
# BLE controller watchdog (mirrors beerboat's refresh_ble_controller_status)
# ---------------------------------------------------------------------------


def run_command_output(command: List[str], timeout_secs: float = 10.0) -> Tuple[int, str]:
    try:
        result = subprocess.run(
            command,
            capture_output=True,
            text=True,
            check=False,
            timeout=timeout_secs,
        )
        merged_output = ((result.stdout or "") + "\n" + (result.stderr or "")).strip()
        return result.returncode, merged_output
    except Exception as exc:
        return 1, str(exc)


def parse_bluetoothctl_controllers(output: str) -> List[str]:
    controllers: List[str] = []
    for line in output.splitlines():
        line = line.strip()
        if not line.startswith("Controller "):
            continue

        parts = line.split()
        if len(parts) >= 2 and ":" in parts[1]:
            controllers.append(normalize_mac(parts[1]))

    return controllers


def bluetoothctl_reports_powered_on() -> bool:
    return_code, output = run_command_output(["bluetoothctl", "show"])
    if return_code != 0:
        return False

    for line in output.splitlines():
        if line.strip().lower() == "powered: yes":
            return True

    return False


def check_tp_link_usb_present() -> bool:
    if shutil.which("lsusb") is None:
        return False

    return_code, output = run_command_output(["lsusb"])
    if return_code != 0:
        return False

    return "2357:0604" in output.lower()


def log_ble_error_once(message: str):
    global last_logged_ble_error

    normalized_message = (message or "").strip()
    if not normalized_message:
        last_logged_ble_error = ""
        return

    if normalized_message != last_logged_ble_error:
        print(normalized_message)
        last_logged_ble_error = normalized_message


def refresh_ble_controller_status(force: bool = False) -> bool:
    global ble_adapter
    global ble_controller_present
    global ble_last_controller_check_at
    global ble_last_error

    now_monotonic = time.monotonic()
    if not force and (now_monotonic - ble_last_controller_check_at) < ble_controller_check_interval_secs:
        return ble_controller_present

    ble_last_controller_check_at = now_monotonic

    if shutil.which("bluetoothctl") is None:
        ble_controller_present = False
        ble_last_error = "bluetoothctl is not available; cannot verify BLE controller"
        return False

    return_code, output = run_command_output(["bluetoothctl", "list"])
    controllers = parse_bluetoothctl_controllers(output if return_code == 0 else "")

    if not controllers and shutil.which("systemctl") is not None:
        run_command_output(["systemctl", "restart", "bluetooth"])
        return_code, output = run_command_output(["bluetoothctl", "list"])
        controllers = parse_bluetoothctl_controllers(output if return_code == 0 else "")

    if controllers:
        ble_controller_present = True
        if not ble_adapter:
            print(f"Bluetooth controller detected: {controllers[0]}")

        if not bluetoothctl_reports_powered_on():
            run_command_output(["bluetoothctl", "power", "on"])
            if not bluetoothctl_reports_powered_on():
                ble_last_error = "Bluetooth controller is present but not powered on"
                return False

        ble_last_error = ""
        return True

    ble_controller_present = False
    usb_presence_hint = (
        "TP-Link UB500 USB adapter was detected by lsusb."
        if check_tp_link_usb_present()
        else "TP-Link UB500 USB adapter was not detected by lsusb."
    )
    ble_last_error = "No Bluetooth controller found in 'bluetoothctl list'. " + usb_presence_hint
    return False


# ---------------------------------------------------------------------------
# Advertisement parsing / node identification
# ---------------------------------------------------------------------------


def is_node_advertisement(device, adv_data) -> bool:
    service_uuids = [str(u).lower() for u in (getattr(adv_data, "service_uuids", []) or [])]
    if NODE_SERVICE_UUID in service_uuids:
        return True

    local_name = getattr(adv_data, "local_name", "") or getattr(device, "name", "") or ""
    return local_name == NODE_NAME


def parse_node_mfg_payload(adv_data) -> Optional[Tuple[int, int]]:
    """Returns (serial, click_presence_bitmap) from manufacturer data, if present."""
    manufacturer_data = getattr(adv_data, "manufacturer_data", {}) or {}
    payload = manufacturer_data.get(MFG_COMPANY_ID)
    if not isinstance(payload, (bytes, bytearray)) or len(payload) < 1:
        return None

    serial = int(payload[0])
    presence = struct.unpack_from("<H", payload, 1)[0] if len(payload) >= 3 else 0
    return serial, presence


def extract_node_serial(device, adv_data) -> Optional[int]:
    parsed = parse_node_mfg_payload(adv_data)
    if parsed is not None:
        return parsed[0]

    # Fall back to the public address pattern A6:B5:C4:D3:BB:xx (xx = serial).
    address = normalize_mac(getattr(device, "address", "") or "")
    if address.startswith(NODE_ADDR_PREFIX + ":"):
        try:
            return int(address.split(":")[-1], 16)
        except ValueError:
            return None

    return None


# ---------------------------------------------------------------------------
# TLV snapshot reassembly
# ---------------------------------------------------------------------------


def parse_snapshot_records(records: bytes) -> dict:
    """Decodes 4-byte TLV records into a flat {click_metric: value} dict."""
    snapshot: dict = {}
    for offset in range(0, len(records) - (RECORD_SIZE - 1), RECORD_SIZE):
        click_id = records[offset]
        metric_id = records[offset + 1]
        raw_value = struct.unpack_from("<h", records, offset + 2)[0]

        click_name = CLICK_NAMES.get(click_id)
        metric_def = METRIC_DEFS.get(metric_id)
        if click_name is None or metric_def is None:
            continue

        key, factor = metric_def
        value = int(raw_value) if factor == 1 else round(raw_value / factor, 2)
        # /IOTCONNECT allows only one level of OBJECT nesting (nodeN.<leaf>),
        # so click and metric are flattened into a single child key.
        snapshot[f"{click_name}_{key}"] = value

    return snapshot


def handle_sensor_chunk(serial: int, data: bytes):
    """Notification handler body for 0xCE02 chunks (runs on the BLE loop thread)."""
    if len(data) < 2:
        return

    seq = data[0]
    flags = data[1]
    payload = data[2:]

    with nodes_lock:
        state = nodes.get(serial)
        if state is None:
            return

        if flags & CHUNK_FLAG_FIRST:
            state.chunk_records = bytearray()
            state.chunk_next_seq = seq

        if state.chunk_records is None:
            # We joined mid-snapshot or discarded earlier chunks; wait for a first chunk.
            return

        if seq != state.chunk_next_seq:
            # Sequence gap: discard the partial snapshot and wait for the next one.
            state.chunk_records = None
            return

        state.chunk_next_seq = (seq + 1) & 0xFF
        usable_len = len(payload) - (len(payload) % RECORD_SIZE)
        state.chunk_records += payload[:usable_len]

        if not (flags & CHUNK_FLAG_LAST):
            return

        snapshot = parse_snapshot_records(bytes(state.chunk_records))
        state.chunk_records = None
        if not snapshot:
            return

        state.last_snapshot = snapshot
        state.last_snapshot_at = time.monotonic()

        # Keep tracked LED state honest if the node reports it on the board click.
        if "board_led_state" in snapshot:
            led_mask = int(snapshot["board_led_state"])
            state.led_rgb = (
                255 if led_mask & 0x01 else 0,
                255 if led_mask & 0x02 else 0,
                255 if led_mask & 0x04 else 0,
            )


# ---------------------------------------------------------------------------
# BLE tasks (run on the dedicated asyncio loop thread)
# ---------------------------------------------------------------------------


async def manage_node(serial: int):
    """Connection task for one node: connect, subscribe, reconnect with backoff."""
    backoff_secs = RECONNECT_BACKOFF_INITIAL_SECS

    while True:
        with nodes_lock:
            state = nodes.get(serial)
            address = state.address if state is not None else ""
        if not address:
            return

        disconnected_event = asyncio.Event()
        ble_client = BleakClient(
            address,
            disconnected_callback=lambda _c: disconnected_event.set(),
        )

        try:
            print(f"node{serial}: connecting to {address}")
            async with connect_lock:
                global active_scanner
                paused_scanner = active_scanner
                if paused_scanner is not None:
                    try:
                        await paused_scanner.stop()
                    except Exception:
                        pass
                try:
                    await ble_client.connect()
                finally:
                    if paused_scanner is not None and active_scanner is paused_scanner:
                        try:
                            await paused_scanner.start()
                        except Exception:
                            pass

            with nodes_lock:
                state.connected = True
                state.client = ble_client
                state.chunk_records = None  # start clean; wait for a first chunk

            print(f"node{serial}: connected")

            def notification_handler(_char, data, node_serial=serial):
                handle_sensor_chunk(node_serial, bytes(data))

            await ble_client.start_notify(SENSOR_DATA_CHAR_UUID, notification_handler)

            interval_secs = node_report_interval_secs
            await ble_client.write_gatt_char(
                CONFIG_CHAR_UUID, struct.pack("<H", interval_secs), response=True
            )
            print(f"node{serial}: reporting interval set to {interval_secs}s")

            backoff_secs = RECONNECT_BACKOFF_INITIAL_SECS
            await disconnected_event.wait()
            print(f"node{serial}: disconnected")
        except Exception as exc:
            print(f"node{serial}: connection error: {exc}")
        finally:
            with nodes_lock:
                state.connected = False
                state.client = None
                state.chunk_records = None
            try:
                await ble_client.disconnect()
            except Exception:
                pass

        print(f"node{serial}: reconnecting in {backoff_secs:.0f}s")
        await asyncio.sleep(backoff_secs)
        backoff_secs = min(backoff_secs * 2, RECONNECT_BACKOFF_MAX_SECS)


def on_advertisement(device, adv_data):
    """BleakScanner detection callback (runs on the BLE loop thread)."""
    if not is_node_advertisement(device, adv_data):
        return

    serial = extract_node_serial(device, adv_data)
    if serial is None:
        return

    existing_task = node_tasks.get(serial)
    if existing_task is not None and not existing_task.done():
        return

    address = normalize_mac(getattr(device, "address", "") or "")
    parsed = parse_node_mfg_payload(adv_data)
    presence_bitmap = parsed[1] if parsed is not None else 0
    print(
        f"Discovered node serial={serial} address={address} clicks_bitmap=0x{presence_bitmap:04X}"
    )

    with nodes_lock:
        if serial not in nodes:
            nodes[serial] = NodeState(serial, address)
        else:
            nodes[serial].address = address

    node_tasks[serial] = asyncio.get_running_loop().create_task(manage_node(serial))


async def discovery_task():
    """Continuous BLE discovery with a controller watchdog and scanner restarts."""
    loop = asyncio.get_running_loop()

    if BleakScanner is None or BleakClient is None:
        log_ble_error_once("bleak package is not available; BLE is disabled")
        return

    while True:
        controller_ok = await loop.run_in_executor(None, refresh_ble_controller_status)
        if not controller_ok:
            log_ble_error_once(ble_last_error)
            await asyncio.sleep(5.0)
            continue

        log_ble_error_once("")

        scanner_kwargs = {}
        if ble_adapter:
            scanner_kwargs["adapter"] = ble_adapter
        scanner = BleakScanner(detection_callback=on_advertisement, **scanner_kwargs)

        try:
            await scanner.start()
            globals()["active_scanner"] = scanner
            print("BLE discovery scanning started")
            while True:
                await asyncio.sleep(ble_controller_check_interval_secs)
                controller_ok = await loop.run_in_executor(None, refresh_ble_controller_status)
                if not controller_ok:
                    log_ble_error_once(ble_last_error)
                    break
        except Exception as exc:
            log_ble_error_once(f"BLE discovery failed: {exc}")
        finally:
            globals()["active_scanner"] = None
            try:
                await scanner.stop()
            except Exception:
                pass

        await asyncio.sleep(3.0)


def ble_thread_main():
    """Entry point of the dedicated BLE thread: owns the asyncio event loop."""
    global ble_loop

    loop = asyncio.new_event_loop()
    asyncio.set_event_loop(loop)
    ble_loop = loop
    loop.create_task(discovery_task())
    loop.run_forever()


def ble_call(coro, timeout_secs: float = BLE_WRITE_TIMEOUT_SECS):
    """Runs a coroutine on the BLE loop from a sync thread and waits for the result."""
    if ble_loop is None or not ble_loop.is_running():
        coro.close()
        raise RuntimeError("BLE event loop is not running")

    future = asyncio.run_coroutine_threadsafe(coro, ble_loop)
    return future.result(timeout_secs)


# ---------------------------------------------------------------------------
# GATT write helpers (coroutines executed on the BLE loop)
# ---------------------------------------------------------------------------


def get_connected_client(serial: int):
    with nodes_lock:
        state = nodes.get(serial)
        if state is None or not state.connected or state.client is None:
            return None
        return state.client


async def write_led(serial: int, red: int, green: int, blue: int):
    ble_client = get_connected_client(serial)
    if ble_client is None:
        raise RuntimeError(f"node{serial} is not connected")

    await ble_client.write_gatt_char(LED_CHAR_UUID, bytes([red, green, blue]), response=True)

    with nodes_lock:
        state = nodes.get(serial)
        if state is not None:
            state.led_rgb = (red, green, blue)

    print(f"node{serial}: LED set to {red},{green},{blue}")


async def write_node_interval(serial: int, interval_secs: int):
    ble_client = get_connected_client(serial)
    if ble_client is None:
        raise RuntimeError(f"node{serial} is not connected")

    await ble_client.write_gatt_char(
        CONFIG_CHAR_UUID, struct.pack("<H", interval_secs), response=True
    )
    print(f"node{serial}: reporting interval set to {interval_secs}s")


# ---------------------------------------------------------------------------
# Telemetry
# ---------------------------------------------------------------------------


def connected_serials() -> List[int]:
    with nodes_lock:
        return sorted(serial for serial, state in nodes.items() if state.connected)


def build_telemetry() -> dict:
    """Maps active nodes (fresh data, sorted by serial) onto fixed slots node1..node4."""
    global last_fresh_serials

    now_monotonic = time.monotonic()

    with nodes_lock:
        connected = sorted(serial for serial, state in nodes.items() if state.connected)
        fresh = sorted(
            serial
            for serial, state in nodes.items()
            if state.last_snapshot is not None
            and (now_monotonic - state.last_snapshot_at) <= NODE_STALE_SECS
        )

        telemetry = {
            "connected_nodes": len(connected),
            "node_serials": ",".join(str(serial) for serial in connected),
        }

        slot_entries = []
        for slot_index, serial in enumerate(fresh[:NODE_SLOT_COUNT]):
            slot_name = f"node{slot_index + 1}"
            slot_entries.append(f"{slot_name}={serial}")
            telemetry[slot_name] = nodes[serial].last_snapshot

        telemetry["slot_map"] = ",".join(slot_entries)

    fresh_set = set(fresh)
    for serial in sorted(fresh_set - last_fresh_serials):
        print(f"node{serial}: reporting data; assigned to a telemetry slot")
    for serial in sorted(last_fresh_serials - fresh_set):
        print(f"node{serial}: no data for {NODE_STALE_SECS:.0f}s; slot released")
    last_fresh_serials = fresh_set

    return telemetry


def safe_send_telemetry(reason: str = "periodic"):
    if client is None or not client.is_connected():
        return
    telemetry = build_telemetry()
    client.send_telemetry(telemetry)
    print(f"Sent {reason} telemetry: {json.dumps(telemetry)}")


def schedule_next_periodic(now_monotonic: Optional[float] = None):
    global next_periodic_telemetry_at
    if now_monotonic is None:
        now_monotonic = time.monotonic()
    next_periodic_telemetry_at = now_monotonic + telemetry_interval_secs


# ---------------------------------------------------------------------------
# C2D commands
# ---------------------------------------------------------------------------


def acknowledge(msg: C2dCommand, code: C2dAck, status: str):
    global last_command_status
    last_command_status = status
    if msg.ack_id is not None:
        client.send_command_ack(msg, code, status)


def clamp_interval(interval_secs: int) -> int:
    return max(MIN_REPORT_INTERVAL_SECS, min(MAX_REPORT_INTERVAL_SECS, interval_secs))


def clamp_channel(channel_value: int) -> int:
    return max(0, min(255, channel_value))


def parse_int_fields(text: str, expected_count: int) -> Optional[List[int]]:
    parts = [part.strip() for part in text.split(",")]
    if len(parts) != expected_count:
        return None
    try:
        return [int(part, 0) for part in parts]
    except ValueError:
        return None


def parse_optional_serial(command_args: List[str]) -> Tuple[bool, Optional[int]]:
    """Returns (ok, serial-or-None). serial None means "all connected nodes"."""
    if len(command_args) == 0:
        return True, None
    if len(command_args) != 1:
        return False, None

    text = command_args[0].strip()
    if not text:
        return True, None
    try:
        return True, int(text, 0)
    except ValueError:
        return False, None


def command_led_write_many(target_serials: List[int], rgb_for_serial) -> Tuple[List[str], List[str]]:
    """Writes LED values to each target; returns (successes, failures) summaries."""
    successes: List[str] = []
    failures: List[str] = []

    for serial in target_serials:
        red, green, blue = rgb_for_serial(serial)
        try:
            ble_call(write_led(serial, red, green, blue))
            successes.append(f"node{serial}={red},{green},{blue}")
        except Exception as exc:
            failures.append(f"node{serial}: {exc}")

    return successes, failures


def on_command(msg: C2dCommand):
    global telemetry_interval_secs
    global node_report_interval_secs

    print("Received command", msg.command_name, msg.command_args, msg.ack_id)

    command_name = msg.command_name
    command_args = msg.command_args or []

    try:
        if command_name == "set_led":
            if len(command_args) != 1:
                acknowledge(msg, C2dAck.CMD_FAILED, "Expected 1 argument as serial,r,g,b")
                return

            fields = parse_int_fields(command_args[0], 4)
            if fields is None:
                acknowledge(msg, C2dAck.CMD_FAILED, "Expected 1 argument as serial,r,g,b")
                return

            serial = fields[0]
            red, green, blue = (clamp_channel(value) for value in fields[1:])
            try:
                ble_call(write_led(serial, red, green, blue))
            except Exception as exc:
                acknowledge(msg, C2dAck.CMD_FAILED, f"node{serial}: {exc}")
                return

            acknowledge(
                msg, C2dAck.CMD_SUCCESS_WITH_ACK, f"node{serial} LED set to {red},{green},{blue}"
            )
            return

        if command_name in ("led_on", "led_off", "led_toggle"):
            parsed_ok, serial = parse_optional_serial(command_args)
            if not parsed_ok:
                acknowledge(msg, C2dAck.CMD_FAILED, "Expected optional argument <serial>")
                return

            target_serials = [serial] if serial is not None else connected_serials()
            if not target_serials:
                acknowledge(msg, C2dAck.CMD_FAILED, "No connected nodes")
                return

            def rgb_for_serial(node_serial: int) -> Tuple[int, int, int]:
                if command_name == "led_on":
                    return 255, 255, 255
                if command_name == "led_off":
                    return 0, 0, 0
                # led_toggle: flip based on the tracked LED state.
                with nodes_lock:
                    state = nodes.get(node_serial)
                    currently_on = state is not None and any(state.led_rgb)
                return (0, 0, 0) if currently_on else (255, 255, 255)

            successes, failures = command_led_write_many(target_serials, rgb_for_serial)

            if not successes:
                acknowledge(msg, C2dAck.CMD_FAILED, "; ".join(failures) or "No nodes written")
                return

            status = f"{command_name}: " + ", ".join(successes)
            if failures:
                status += " | failed: " + "; ".join(failures)
            acknowledge(msg, C2dAck.CMD_SUCCESS_WITH_ACK, status)
            return

        if command_name == "set_reporting_interval":
            if len(command_args) != 1:
                acknowledge(
                    msg, C2dAck.CMD_FAILED, 'Expected 1 argument as "<seconds>" or "<serial>,<seconds>"'
                )
                return

            fields_one = parse_int_fields(command_args[0], 1)
            fields_two = parse_int_fields(command_args[0], 2)

            if fields_one is not None:
                # Global form: sets BOTH the node notify interval and the publish cadence.
                interval_secs = clamp_interval(fields_one[0])
                node_report_interval_secs = interval_secs
                telemetry_interval_secs = float(interval_secs)

                failures: List[str] = []
                written = 0
                for node_serial in connected_serials():
                    try:
                        ble_call(write_node_interval(node_serial, interval_secs))
                        written += 1
                    except Exception as exc:
                        failures.append(f"node{node_serial}: {exc}")

                status = (
                    f"Reporting interval set to {interval_secs}s "
                    f"(publish cadence updated, {written} node(s) written)"
                )
                if failures:
                    status += " | failed: " + "; ".join(failures)
                acknowledge(msg, C2dAck.CMD_SUCCESS_WITH_ACK, status)
                return

            if fields_two is not None:
                # Per-node form: writes only that node's 0xCE04 characteristic.
                node_serial = fields_two[0]
                interval_secs = clamp_interval(fields_two[1])
                try:
                    ble_call(write_node_interval(node_serial, interval_secs))
                except Exception as exc:
                    acknowledge(msg, C2dAck.CMD_FAILED, f"node{node_serial}: {exc}")
                    return

                acknowledge(
                    msg,
                    C2dAck.CMD_SUCCESS_WITH_ACK,
                    f"node{node_serial} reporting interval set to {interval_secs}s",
                )
                return

            acknowledge(
                msg, C2dAck.CMD_FAILED, 'Expected 1 argument as "<seconds>" or "<serial>,<seconds>"'
            )
            return

        acknowledge(msg, C2dAck.CMD_FAILED, "Not Implemented")
    except Exception as exc:
        acknowledge(msg, C2dAck.CMD_FAILED, f"{command_name} failed: {exc}")


# ---------------------------------------------------------------------------
# /IOTCONNECT client lifecycle and main loop
# ---------------------------------------------------------------------------


def on_disconnect(reason: str, disconnected_from_server: bool):
    print("Disconnected%s. Reason: %s" % (" from server" if disconnected_from_server else "", reason))


def ensure_connected():
    if client.is_connected():
        return

    print("(re)connecting...")
    client.connect()
    if not client.is_connected():
        raise RuntimeError("Unable to connect to /IOTCONNECT")


def run_loop():
    global last_error

    while True:
        ensure_connected()

        try:
            safe_send_telemetry(reason="periodic")
            last_error = ""
        except Exception as exc:
            last_error = str(exc)
            print(last_error)

        schedule_next_periodic(time.monotonic())

        while time.monotonic() < next_periodic_telemetry_at:
            time.sleep(0.25)


def main():
    global client

    try:
        device_config = DeviceConfig.from_iotc_device_config_json_file(
            device_config_json_path=str(CONFIG_DIR / "iotcDeviceConfig.json"),
            device_cert_path=str(CONFIG_DIR / "device-cert.pem"),
            device_pkey_path=str(CONFIG_DIR / "device-pkey.pem"),
        )
    except DeviceConfigError as exc:
        print(exc)
        sys.exit(1)

    client = Client(
        config=device_config,
        callbacks=Callbacks(
            command_cb=on_command,
            disconnected_cb=on_disconnect,
        ),
    )

    print("Connecting to /IOTCONNECT...")
    client.connect()
    if not client.is_connected():
        print("Unable to connect. Exiting.")
        sys.exit(2)

    print("Connected to /IOTCONNECT")

    if not refresh_ble_controller_status(force=True):
        log_ble_error_once(ble_last_error)

    # BLE discovery/connection management runs on its own asyncio loop thread.
    ble_thread = threading.Thread(target=ble_thread_main, name="ble-loop", daemon=True)
    ble_thread.start()

    safe_send_telemetry(reason="startup")
    schedule_next_periodic()

    try:
        run_loop()
    except KeyboardInterrupt:
        print("Exiting.")
        if client is not None and client.is_connected():
            try:
                safe_send_telemetry(reason="shutdown")
                client.disconnect()
            except Exception as exc:
                print(f"Ignoring shutdown cleanup error: {exc}")
        sys.exit(0)
    except Exception as exc:
        print(str(exc))
        safe_send_telemetry(reason="error")
        sys.exit(1)


if __name__ == "__main__":
    main()
