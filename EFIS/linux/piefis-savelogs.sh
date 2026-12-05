#!/bin/sh
# Save the logs that are kept in RAM to the SD card at a clean shutdown (SD_CARD.md change 4).
# Run by piefis-savelogs.service when it stops: after the EFIS server has stopped, before /var/log goes.
# Keeps the last 3 shutdowns: ~/saved_logs/shutdown-1 is the newest.
VERSION="1.0.0"

DIR=/home/david/saved_logs
mkdir -p "$DIR"
rm -rf "$DIR/shutdown-3"
[ -d "$DIR/shutdown-2" ] && mv "$DIR/shutdown-2" "$DIR/shutdown-3"
[ -d "$DIR/shutdown-1" ] && mv "$DIR/shutdown-1" "$DIR/shutdown-2"
mkdir "$DIR/shutdown-1"
cp -p /var/log/piefis.log* "$DIR/shutdown-1/" 2>/dev/null
journalctl -b --no-pager -o short-iso > "$DIR/shutdown-1/journal.txt" 2>&1
echo "saved by piefis-savelogs.sh $VERSION at $(date), up $(cut -d' ' -f1 /proc/uptime) s" > "$DIR/shutdown-1/saved.txt"
chown -R david:david "$DIR"
sync
