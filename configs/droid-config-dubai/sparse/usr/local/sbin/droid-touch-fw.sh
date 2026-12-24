#!/bin/sh
for i in $(seq 1 30); do
    [ -d /vendor/firmware ] && [ -f /sys/class/touchscreen/primary/ic_ver ] && break
    sleep 1
done
if [ -d /vendor/firmware ] && grep -q "Build ID: 0000" /sys/class/touchscreen/primary/ic_ver 2>/dev/null; then
    rmmod goodix_brl_mmi 2>/dev/null || true
    echo -n /vendor/firmware > /sys/module/firmware_class/parameters/path
    modprobe goodix_brl_mmi
    sleep 2
    echo -n /vendor/firmware_mnt/image > /sys/module/firmware_class/parameters/path
fi
if [ -w /sys/devices/platform/goodix_ts.0/gesture/enable ]; then
    [ "$(cat /sys/devices/platform/goodix_ts.0/gesture/enable 2>/dev/null)" = "0" ] || echo 0 > /sys/devices/platform/goodix_ts.0/gesture/enable
fi
