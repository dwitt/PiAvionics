# The Pi's SD card: step 1, logs in RAM and timers off

PLAN.md item 30, step 1 (David, 2026-12-05). Wear is not the concern (about 11 MB an hour was written before this);
a power cut while the Pi is writing is, because a consumer SD card can damage more than the file being written.
After these changes the card is written almost only when a setting really changes (the Menu, airspeed limits,
orientation files) and at a clean shutdown.

Each change stands alone and can be undone alone. The files are in `~/EFIS/linux/` on the Pi (copied by hand with
scp; `copytopiefis.sh` does not copy this folder). A reboot is needed after changes 2 and 6.

Trade-off: the logs live in RAM. A clean shutdown (the GPIO17 button, `sudo poweroff`, a reboot) saves them to
`~/saved_logs/` (change 4); a power pull or a crash loses that session's logs. To chase a crash on the bench, undo
change 1 for a while so the system log is on the card again.

Not changed, on purpose: the clock file `/var/lib/systemd/timesync/clock` (one tiny file; gives a sensible time after
a reboot, the Pi has no RTC), cloud-init (runs at each boot; turning it off risks the network setup, see step 3),
Samba's small database files (the `flightplans` share), the EFIS settings files (written only on a change).

## 1. The system log in RAM

The journal goes to `/run/log/journal`, at most 32 MB, instead of `/var/log/journal` on the card.

    sudo rm /etc/systemd/journald.conf.d/50-persistent.conf
    sudo cp ~/EFIS/linux/journald-volatile.conf /etc/systemd/journald.conf.d/50-volatile.conf
    sudo systemctl restart systemd-journald

Undo: remove `50-volatile.conf` and put back `50-persistent.conf`:

    [Journal]
    Storage=persistent
    SystemMaxUse=50M
    SyncIntervalSec=5m

## 2. /var/log in RAM

The server log `piefis.log`, Samba's logs (written all the time, even with no one using the share), login records and
the cloud-init log all go to RAM. `size=256M` is a limit, not a reservation.

    mkdir -p ~/saved_logs/old && sudo cp -a /var/log/. ~/saved_logs/old/ && sudo chown -R david:david ~/saved_logs
    sudo cp ~/EFIS/linux/piefis-varlog.tmpfiles /etc/tmpfiles.d/piefis-varlog.conf
    sudo cp ~/EFIS/linux/piefis.service /etc/systemd/system/piefis.service     # adds RequiresMountsFor=/var/log
    echo 'tmpfs /var/log tmpfs defaults,noatime,nosuid,nodev,mode=0755,size=256M 0 0' | sudo tee -a /etc/fstab
    sudo systemctl daemon-reload
    # reboot; then the old files under the mount (hidden, still on the card) can be removed later if wanted

`piefis-varlog.tmpfiles` makes the folders and files programs expect in an empty /var/log at boot.
`piefis.service` starts early (`DefaultDependencies=false`), so it now waits for /var/log.

Undo: delete the `tmpfs /var/log` line from `/etc/fstab` and reboot (the old /var/log on the card comes back).

## 3. Log rotation every hour, its state in RAM

A full /var/log would make the server's next log line fail, so logrotate runs hourly (`piefis.log` rotates at 5 MB).
Its state file is written at every run, so it goes to /var/log too.

    sudo mkdir -p /etc/systemd/system/logrotate.timer.d /etc/systemd/system/logrotate.service.d
    sudo cp ~/EFIS/linux/logrotate-timer-hourly.conf /etc/systemd/system/logrotate.timer.d/piefis-hourly.conf
    sudo cp ~/EFIS/linux/logrotate-service-state.conf /etc/systemd/system/logrotate.service.d/piefis-state.conf
    sudo systemctl daemon-reload && sudo systemctl restart logrotate.timer

Undo: remove the two files, `sudo systemctl daemon-reload && sudo systemctl restart logrotate.timer`.

## 4. Logs saved at a clean shutdown

`piefis-savelogs.service` does nothing at boot. When it is stopped (at shutdown, after the EFIS server has stopped) it
runs `piefis-savelogs.sh`, which writes `piefis.log*` and the system log of that boot (`journal.txt`) to
`~/saved_logs/shutdown-1` (the newest); the last 3 shutdowns are kept.

    sudo cp ~/EFIS/linux/piefis-savelogs.service /etc/systemd/system/
    sudo systemctl daemon-reload && sudo systemctl enable --now piefis-savelogs.service

Undo: `sudo systemctl disable --now piefis-savelogs.service` (that saves the logs once more) and remove the file.

## 5. Timers off

Updates are done by hand, on the ground (`sudo apt update && sudo apt full-upgrade`).

    sudo systemctl disable --now apt-daily.timer apt-daily-upgrade.timer man-db.timer dpkg-db-backup.timer e2scrub_all.timer

Kept: `fstrim.timer` (weekly; tells the card which blocks are free, which helps it), `systemd-tmpfiles-clean.timer`,
`logrotate.timer` (change 3).

Undo: the same with `enable --now`.

## 6. Swap in RAM only

Swap was already in RAM (zram), but zram wrote idle pages to a 2 GB file `/var/swap` on the card now and then
(`rpi-zram-writeback.timer`). With `Mechanism=zram` the file is removed and the timer goes. Swap use was 0 with
7 GB of RAM free.

    sudo mkdir -p /etc/rpi/swap.conf.d
    sudo cp ~/EFIS/linux/swap-zram-only.conf /etc/rpi/swap.conf.d/90-piefis.conf
    # reboot

Undo: remove `90-piefis.conf` and reboot (the file comes back).

## Checks

    findmnt /var/log                       # tmpfs
    journalctl --header | head -3          # File path: /run/log/journal/...
    cat /proc/swaps                        # /dev/zram0 only
    systemctl list-timers                  # no apt, man-db, dpkg-db-backup, e2scrub, zram writeback
    awk '$3=="mmcblk0p2"{print $10*512/1048576 " MB written since boot"}' /proc/diskstats

Then press the shutdown button, power up, and look in `~/saved_logs/shutdown-1`.
