#!/bin/sh
set -e
DEV=rmnet_data4
MUX=5
STATE=/run/jio-wds.out
RESOLV=/run/jio-resolv.conf
TAYGA_CONF=/run/jio-tayga.conf

cleanup() {
    [ -n "$TAYGA_PID" ] && kill "$TAYGA_PID" 2>/dev/null || true
    [ -n "$WDS_PID" ] && kill "$WDS_PID" 2>/dev/null || true
    ip link set "$DEV" down 2>/dev/null || true
    ip link del clat 2>/dev/null || true
    rm -f "$STATE" "$RESOLV" "$TAYGA_CONF"
}
trap cleanup EXIT INT TERM

for i in $(seq 1 30); do
    ip link show "$DEV" >/dev/null 2>&1 && break
    sleep 1
done

# Wait quietly if no SIM is present in /ril_0 (avoids QMI/restart wakeups without SIM)
while true; do
    sim_present=$(dbus-send --system --print-reply --dest=org.ofono /ril_0 \
        org.ofono.SimManager.GetProperties 2>/dev/null | grep -A 1 '"Present"' | grep -c 'boolean true' || true)
    [ "${sim_present:-0}" -ge 1 ] && break
    sleep 120
done

: > "$STATE"
/usr/local/bin/wds_up jionet "$MUX" -1 > "$STATE" 2>&1 &
WDS_PID=$!

for i in $(seq 1 20); do
    grep -q '^IPV6_ADDR=' "$STATE" && break
    sleep 0.5
done

ADDR=$(grep '^IPV6_ADDR=' "$STATE" | cut -d= -f2)
DNS1=$(grep '^IPV6_DNS1=' "$STATE" | cut -d= -f2)
DNS2=$(grep '^IPV6_DNS2=' "$STATE" | cut -d= -f2)
MTU=$(grep '^MTU=' "$STATE" | cut -d= -f2)
[ -n "$ADDR" ] || { echo "jio-wds-data: no IPV6_ADDR"; cat "$STATE"; exit 1; }

ip link set "$DEV" mtu "${MTU:-1400}" up
ip -6 addr flush dev "$DEV"
ip -6 addr add "$ADDR" dev "$DEV"
sysctl -w net.ipv6.conf.${DEV}.use_tempaddr=0 net.ipv6.conf.rmnet_data2.accept_ra_defrtr=0 >/dev/null 2>&1 || true
ip -6 route replace default dev "$DEV" metric 50

{
    [ -n "$DNS1" ] && echo "nameserver $DNS1"
    [ -n "$DNS2" ] && [ "$DNS2" != "$DNS1" ] && echo "nameserver $DNS2"
} > "$RESOLV"

# Bring up IPv4 via tayga CLAT (Jio NAT64 prefix 64:ff9b::/96)
sysctl -w net.ipv4.ip_forward=1 net.ipv6.conf.all.forwarding=1 >/dev/null 2>&1 || true
if [ -x /usr/sbin/tayga ] && [ -c /dev/net/tun ]; then
    PREFIX=$(echo "$ADDR" | cut -d: -f1-4)
    CLAT_V6="${PREFIX}:0:0:0:192"
    cat << TEOF > "$TAYGA_CONF"
tun-device clat
ipv4-addr 192.0.0.1
ipv6-addr ${PREFIX}:0:0:0:1
prefix 64:ff9b::/96
map 192.0.0.2 $CLAT_V6
TEOF
sysctl -w net.ipv4.ip_forward=1 net.ipv6.conf.all.forwarding=1 >/dev/null 2>&1 || true
    /usr/sbin/tayga --config "$TAYGA_CONF" --nodetach >/dev/null 2>&1 &
    TAYGA_PID=$!
    sleep 1
    ip link set clat mtu 1372 up 2>/dev/null || true
    ip addr replace 192.0.0.2/29 dev clat 2>/dev/null || true
    ip route replace default dev clat 2>/dev/null || true
    ip -6 route replace "$CLAT_V6/128" dev clat 2>/dev/null || true

    # NAT + MSS clamping for ConnMan hotspot (tether -> clat)
    iptables -t nat -C POSTROUTING -o clat -j MASQUERADE 2>/dev/null || \
        iptables -t nat -A POSTROUTING -o clat -j MASQUERADE 2>/dev/null || true
    iptables -t mangle -C FORWARD -p tcp --tcp-flags SYN,RST SYN -j TCPMSS --clamp-mss-to-pmtu 2>/dev/null || \
        iptables -t mangle -A FORWARD -p tcp --tcp-flags SYN,RST SYN -j TCPMSS --clamp-mss-to-pmtu 2>/dev/null || true
    ip6tables -t mangle -C FORWARD -p tcp --tcp-flags SYN,RST SYN -j TCPMSS --clamp-mss-to-pmtu 2>/dev/null || \
        ip6tables -t mangle -A FORWARD -p tcp --tcp-flags SYN,RST SYN -j TCPMSS --clamp-mss-to-pmtu 2>/dev/null || true
fi

wait "$WDS_PID"
