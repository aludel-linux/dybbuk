#!/bin/bash
# The whole system of the test machine. It says what it is, does what is asked in the arguments of the disk
# called "orders", and restarts without unmounting anything, as after a loss of power: so there is a log to replay.
export PATH=/usr/bin HOME=/root TERM=dumb LC_ALL=C.UTF-8
exec </dev/null >/dev/ttyS0 2>&1
mountpoint -q /proc || mount -t proc p /proc; mountpoint -q /sys || mount -t sysfs s /sys; mountpoint -q /dev || mount -t devtmpfs d /dev
mount -t tmpfs t /run; mount -t tmpfs t /tmp; mount -t efivarfs e /sys/firmware/efi/efivars
echo "guest: kernel $(uname -r)"
echo "guest: root $(findmnt -no OPTIONS / | grep -o 'subvol=.*')"
echo "guest: arguments $(cat /proc/cmdline)"
echo "guest: up $(cut -d' ' -f1 /proc/uptime)"
mount -o remount,rw /
bash -c "$(tr -d '\0' < /dev/vdc)" 2>&1 | sed 's/^/order: /'
echo x > /last; sync /last
echo "guest: end"
sleep 0.3
echo b > /proc/sysrq-trigger
sleep 9
