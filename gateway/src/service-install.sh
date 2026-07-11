#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (C) 2026 Avnet

set -e

SERVICE_NAME="generic-ble-gateway.service"
SERVICE_PATH="/etc/systemd/system/${SERVICE_NAME}"
APP_DIR="/opt/generic-ble"
APP_FILE="${APP_DIR}/app.py"

if ! command -v systemctl >/dev/null 2>&1; then
  echo "systemctl is not available; skipping service installation."
  exit 0
fi

if [ ! -f "$APP_FILE" ]; then
  echo "Expected app file not found at $APP_FILE"
  exit 1
fi

cat > "$SERVICE_PATH" <<'EOF'
[Unit]
Description=Generic BLE Gateway Service
After=network-online.target bluetooth.service
Wants=network-online.target
Conflicts=beerboat-gateway.service

[Service]
Type=simple
WorkingDirectory=/opt/generic-ble
Environment=PYTHONUNBUFFERED=1
ExecStart=/usr/bin/env python3 -u /opt/generic-ble/app.py
StandardOutput=journal
StandardError=journal
SyslogIdentifier=generic-ble-gateway
Restart=always
RestartSec=2
User=root

[Install]
WantedBy=multi-user.target
EOF

systemctl daemon-reload
systemctl enable --now "$SERVICE_NAME"
systemctl status "$SERVICE_NAME" --no-pager --lines=5 || true

echo "Service installed and started: $SERVICE_NAME"
