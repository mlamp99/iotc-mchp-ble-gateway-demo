#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (C) 2026 Avnet

set -e

export PIP_ROOT_USER_ACTION=ignore

warn() {
  echo "WARNING: $1"
}

install_rtl8761bu_firmware() {
  local fw_dir="/lib/firmware/rtl_bt"
  local fw_bin="$fw_dir/rtl8761bu_fw.bin"
  local cfg_bin="$fw_dir/rtl8761bu_config.bin"
  local fw_url="https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/rtl_bt/rtl8761bu_fw.bin"
  local cfg_url="https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/rtl_bt/rtl8761bu_config.bin"

  mkdir -p "$fw_dir"

  if [ ! -s "$fw_bin" ]; then
    if command -v wget >/dev/null 2>&1; then
      if wget -O "$fw_bin" "$fw_url"; then
        echo "Installed rtl8761bu firmware blob."
      else
        warn "Unable to download rtl8761bu firmware blob."
      fi
    else
      warn "wget not found; cannot auto-download rtl8761bu firmware."
    fi
  fi

  if [ ! -s "$cfg_bin" ]; then
    if command -v wget >/dev/null 2>&1; then
      if wget -O "$cfg_bin" "$cfg_url"; then
        echo "Installed rtl8761bu config blob."
      else
        warn "Unable to download rtl8761bu config blob."
      fi
    else
      warn "wget not found; cannot auto-download rtl8761bu config blob."
    fi
  fi

  if [ -s "$fw_bin" ]; then
    ln -sf rtl8761bu_fw.bin "$fw_dir/rtl8761bu_fw"
  fi
  if [ -s "$cfg_bin" ]; then
    ln -sf rtl8761bu_config.bin "$fw_dir/rtl8761bu_config"
  fi
}

bring_up_bluetooth_controller() {
  if ! command -v bluetoothctl >/dev/null 2>&1; then
    return
  fi

  if command -v systemctl >/dev/null 2>&1; then
    systemctl restart bluetooth || true
  fi

  for dev in /sys/bus/usb/devices/*; do
    if [ -f "$dev/idVendor" ] && [ -f "$dev/idProduct" ]; then
      if [ "$(cat "$dev/idVendor" 2>/dev/null)" = "2357" ] && [ "$(cat "$dev/idProduct" 2>/dev/null)" = "0604" ]; then
        if [ -e "$dev/authorized" ]; then
          echo 0 > "$dev/authorized" || true
          sleep 1
          echo 1 > "$dev/authorized" || true
          sleep 1
        fi
      fi
    fi
  done

  bluetoothctl power on >/dev/null 2>&1 || true
}

if python3 -m pip install --break-system-packages iotconnect-sdk-lite bleak; then
  echo "Verified Python package availability for iotconnect-sdk-lite and bleak."
else
  warn "Unable to install iotconnect-sdk-lite and bleak automatically."
  echo "The app can still run if compatible versions are already present on the board."
fi

if command -v bluetoothctl >/dev/null 2>&1; then
  echo "Verified bluetoothctl is available."
else
  warn "bluetoothctl is not available."
  echo "Install BlueZ userspace tools if BLE scanning fails."
fi

install_rtl8761bu_firmware
bring_up_bluetooth_controller

if [ -f "./service-install.sh" ]; then
  chmod +x ./service-install.sh
fi

if [ -f "./service-remove.sh" ]; then
  chmod +x ./service-remove.sh
fi

if [ -x "./service-install.sh" ]; then
  ./service-install.sh || warn "Unable to install/start the generic-ble-gateway service automatically."
else
  warn "service-install.sh not found; gateway service was not configured."
fi

if command -v bluetoothctl >/dev/null 2>&1; then
  bluetoothctl list || true
fi

echo "Installation complete."
