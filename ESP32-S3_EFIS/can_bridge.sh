#!/bin/bash
#
# can_bridge.sh - VERSION 1.1.0
#
# Connects the round backup EFIS (Qualia ESP32-S3) to the Pi EFIS's CAN bus
# over its USB serial port, until the backup EFIS has its own CAN transceiver.
# Both ways:
#
#   Bus to Qualia: on the Pi, candump prints every frame on can0 in its log
#   format, e.g. "(1764454905.123456) can0 028#0000590100000000". Only the
#   frame (028#0000590100000000) is written to the Qualia, one line each.
#
#   Qualia to bus: the Qualia prints each frame it wants to send as
#   "TX 02F#E4031C2E00000000"; those lines go to the Pi and cansend puts them
#   on can0. Everything else the Qualia prints (its debug lines) is shown
#   here, on standard error.
#
# BackupEFIS.ino must be built with SERIAL_CAN_BRIDGE (and without SIMULATE);
# CanInput.ino decodes the lines and canSend() prints the TX lines.
#
# Usage: ESP32-S3_EFIS/can_bridge.sh [serial port]   (Ctrl-C to stop)
#   default port /dev/cu.usbmodem101; the Pi is david@pi-efis.local, or set PI

PORT="${1:-/dev/cu.usbmodem101}"
PI="${PI:-david@pi-efis.local}"

# Raw mode: no changes to the text either way
stty -f "$PORT" 115200 raw -echo || exit 1

# Stop both directions together
trap 'kill 0' EXIT

echo "CAN bridge: $PI can0 <-> $PORT (Ctrl-C to stop)" >&2

# Bus to Qualia. stdbuf -oL: candump sends each line at once (piped, it would
# otherwise wait to fill a 4 kB buffer, and the frames would arrive in bursts)
ssh -o BatchMode=yes "$PI" 'stdbuf -oL candump -L can0' \
	| awk '{ print $3; fflush() }' > "$PORT" &

# Qualia to bus: TX lines to cansend on the Pi, the rest shown here
cat "$PORT" \
	| awk '{ sub(/\r$/, "") }
		/^TX / { print substr($0, 4); fflush(); next }
		{ print > "/dev/stderr"; fflush("/dev/stderr") }' \
	| ssh -o BatchMode=yes "$PI" 'while read -r frame; do cansend can0 "$frame"; done'
