#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (C) 2026 Avnet

set -e

SERVICE_NAME="generic-ble-gateway.service"
SERVICE_PATH="/etc/systemd/system/${SERVICE_NAME}"

if ! command -v systemctl >/dev/null 2>&1; then
  echo "systemctl is not available; nothing to remove."
  exit 0
fi

# Stop first, then remove service artifacts.
systemctl stop "$SERVICE_NAME" >/dev/null 2>&1 || true
systemctl disable "$SERVICE_NAME" >/dev/null 2>&1 || true

if [ -f "$SERVICE_PATH" ]; then
  rm -f "$SERVICE_PATH"
fi

systemctl daemon-reload
systemctl reset-failed "$SERVICE_NAME" >/dev/null 2>&1 || true

echo "Service removed: $SERVICE_NAME"
