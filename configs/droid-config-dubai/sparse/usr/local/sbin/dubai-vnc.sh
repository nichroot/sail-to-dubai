#!/bin/sh
set -e

VTOUCH_PID=""
cleanup() {
    [ -n "$VTOUCH_PID" ] && kill "$VTOUCH_PID" 2>/dev/null || true
}
trap cleanup EXIT INT TERM

# 1. Start virtual multitouch device (required by lipstick2vnc when physical touch is unloaded)
pkill lipstick2vnc 2>/dev/null || true
pkill vtouch 2>/dev/null || true
/usr/local/bin/vtouch >/run/vtouch.log 2>&1 &
VTOUCH_PID=$!

EV=""
for i in $(seq 1 20); do
    EV=$(awk '/vnc-vtouch/{f=1} f && /Handlers/{for(j=1;j<=NF;j++) if($j~/^event/) print $j; exit}' /proc/bus/input/devices)
    [ -n "$EV" ] && [ -e "/dev/input/$EV" ] && break
    sleep 0.25
done
[ -n "$EV" ] && chmod 0666 "/dev/input/$EV"
[ -c /dev/uinput ] && chmod 0666 /dev/uinput

# 2. Allow VNC over USB (idempotent)
iptables -C INPUT -i usb0 -p tcp --dport 5900 -j ACCEPT 2>/dev/null || \
    iptables -I INPUT -i usb0 -p tcp --dport 5900 -j ACCEPT 2>/dev/null || true

# 3. Wait for Wayland compositor
for i in $(seq 1 60); do
    [ -S /run/display/wayland-0 ] && pidof lipstick >/dev/null 2>&1 && break
    sleep 1
done

# 4. Run lipstick2vnc as defaultuser (stays idle until a VNC client connects)
su - defaultuser -c 'XDG_RUNTIME_DIR=/run/user/100000 WAYLAND_DISPLAY=../../display/wayland-0 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/100000/dbus/user_bus_socket QT_QPA_PLATFORM=wayland /usr/bin/lipstick2vnc --scale 0.4 --buffers 2 -k'
