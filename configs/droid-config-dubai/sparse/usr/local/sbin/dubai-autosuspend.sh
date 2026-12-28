#!/bin/sh
# Userspace autosuspend daemon for Motorola Edge 30 (dubai)
# Needed because kernel CONFIG_PM_AUTOSLEEP is not set.
# Sleeps ONLY when display is off (>=10s after screen-off, >=2s on background wake),
# unplugged, and no active call.
# Note: Do NOT read /sys/power/wakeup_count here — it blocks indefinitely when
# any wakeup source is active; `echo mem > /sys/power/state` safely returns EBUSY.

LOG=/run/dubai-autosuspend.log
OFF_SECS=0
FAST_RESUSPEND=0

log() {
    [ -f "$LOG" ] && [ "$(wc -c < "$LOG")" -gt 65536 ] && tail -n 100 "$LOG" > "${LOG}.tmp" && mv "${LOG}.tmp" "$LOG"
    echo "[$(date +%H:%M:%S)] $*" >> "$LOG"
}

display_off() {
    st=$(dbus-send --system --print-reply --dest=com.nokia.mce /com/nokia/mce/request \
        com.nokia.mce.request.get_display_status 2>/dev/null | awk -F'"' '/string/{print $2; exit}')
    [ "$st" = "off" ]
}

usb_unplugged() {
    bst=$(cat /sys/class/power_supply/battery/status 2>/dev/null)
    [ "$bst" = "Discharging" ] || return 1
    for p in /sys/class/power_supply/usb/online /sys/class/power_supply/pc_port/online /sys/class/power_supply/wireless/online; do
        [ -r "$p" ] && [ "$(cat "$p" 2>/dev/null)" = "1" ] && return 1
    done
    return 0
}

no_active_call() {
    calls=$(dbus-send --system --print-reply --dest=org.ofono /ril_0 \
        org.ofono.VoiceCallManager.GetCalls 2>/dev/null | grep -c 'object path "/ril_0/voicecall' || true)
    [ "${calls:-0}" -eq 0 ]
}

log "dubai-autosuspend started (fast-resuspend mode)"

while true; do
    if display_off && usb_unplugged && no_active_call; then
        if [ "$FAST_RESUSPEND" -eq 1 ]; then
            NEED=0
        else
            NEED=10
        fi
        if [ "$OFF_SECS" -ge "$NEED" ]; then
            if display_off && usb_unplugged && no_active_call; then
                [ -d /sys/class/net/wlan0 ] && /usr/sbin/iw dev wlan0 set power_save on 2>/dev/null || true
                log "entering suspend"
                echo mem > /sys/power/state 2>/dev/null
                rc=$?
                log "wake rc=$rc"
                OFF_SECS=0
                if [ "$rc" -eq 0 ] && display_off; then
                    FAST_RESUSPEND=1
                    sleep 2
                else
                    FAST_RESUSPEND=0
                    sleep 5
                fi
                continue
            fi
        fi
        OFF_SECS=$((OFF_SECS + 5))
    else
        OFF_SECS=0
        FAST_RESUSPEND=0
    fi
    sleep 5
done
