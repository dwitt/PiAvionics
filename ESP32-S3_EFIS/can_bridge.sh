#!/bin/bash
#
# can_bridge.sh - VERSION 1.0.0
#
# Sends the Pi EFIS's CAN bus to the round backup EFIS (Qualia ESP32-S3) over
# its USB serial port, until the backup EFIS has its own CAN transceiver.
#
# On the Pi, candump prints every frame on can0 in its log format, e.g.
#    (1764454905.123456) can0 028#0000590100000000
# This keeps only the frame (028#0000590100000000) and writes it to the
# Qualia, one line each. BackupEFIS.ino must be built with SERIAL_CAN_BRIDGE
# (and without SIMULATE); CanInput.ino decodes the lines.
#
# Usage: ESP32-S3_EFIS/can_bridge.sh [serial port]   (Ctrl-C to stop)
#   default port /dev/cu.usbmodem101; the Pi is david@pi-efis.local, or set PI

PORT="${1:-/dev/cu.usbmodem101}"
PI="${PI:-david@pi-efis.local}"

# Raw mode: no changes to the text on the way out
stty -f "$PORT" 115200 raw -echo || exit 1

echo "CAN bridge: $PI can0 -> $PORT (Ctrl-C to stop)"
# stdbuf -oL: candump sends each line at once (piped, it would otherwise wait
# to fill a 4 kB buffer, and the frames would arrive in bursts)
ssh -o BatchMode=yes "$PI" 'stdbuf -oL candump -L can0' \
	| awk '{ print $3; fflush() }' > "$PORT"
