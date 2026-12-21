#!/bin/sh
LOCK=/run/dubai-usb-hotplug.lock
[ -e "$LOCK" ] && exit 0
touch "$LOCK"
trap "rm -f $LOCK" EXIT

sleep 1
grep -q "\[device\]" /sys/class/typec/port0/data_role 2>/dev/null || exit 0
[ "$(cat /sys/class/power_supply/usb/online 2>/dev/null)" = "1" ] || exit 0
[ "$(cat /sys/class/android_usb/android0/state 2>/dev/null)" = "CONFIGURED" ] && {
    /sbin/ifconfig usb0 192.168.2.15 up 2>/dev/null || true
    exit 0
}

echo "" > /sys/kernel/config/usb_gadget/g1/UDC 2>/dev/null || true
echo none > /sys/devices/platform/soc/a600000.ssusb/mode 2>/dev/null || true
sleep 1
echo peripheral > /sys/devices/platform/soc/a600000.ssusb/mode 2>/dev/null || true
sleep 1
echo a600000.dwc3 > /sys/kernel/config/usb_gadget/g1/UDC 2>/dev/null || true
sleep 1
/sbin/ifconfig usb0 192.168.2.15 up 2>/dev/null || /sbin/ifconfig rndis0 192.168.2.15 up 2>/dev/null || true
