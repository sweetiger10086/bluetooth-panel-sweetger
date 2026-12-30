#!/usr/bin/env bash
# Privileged helper for Bluetooth Panel Sweetger.
# Invoked as: sudo -n bt-admin-helper.sh [restart|power-on]
set -u

if [ "${EUID:-$(id -u)}" -ne 0 ]; then
    exec pkexec "$0" "$@"
fi

export PATH=/usr/sbin:/usr/bin:/sbin:/bin
action="${1:-restart}"
case "$action" in
    restart|power-on) ;;
    *)
        echo "unsupported action: $action" >&2
        exit 2
        ;;
esac

# Soft rfkill blocks are the usual reason a desktop toggle cannot turn the
# radio back on.  BlueZ can then power the adapter through its own D-Bus API.
/usr/sbin/rfkill unblock bluetooth 2>/dev/null || true

case "$action" in
    restart)
        systemctl enable bluetooth >/dev/null 2>&1 || true
        systemctl restart bluetooth 2>/dev/null || true
        ;;
    power-on)
        systemctl start bluetooth 2>/dev/null || true
        ;;
esac

# Wait for bluetoothd's D-Bus name, then power the default adapter on.
for _ in $(seq 1 50); do
    bluetoothctl list >/dev/null 2>&1 && break
    sleep 0.1
done
if [ "$action" = "power-on" ]; then
    bluetoothctl power on >/dev/null 2>&1 || true
fi

# Intel Bluetooth controllers are often attached over USB with aggressive
# autosuspend, which makes them disappear after resume.
for dev in /sys/bus/usb/devices/*; do
    if [ -r "$dev/idVendor" ] && [ "$(cat "$dev/idVendor" 2>/dev/null)" = "8087" ]; then
        [ -w "$dev/power/control" ] && echo on > "$dev/power/control" 2>/dev/null || true
        [ -w "$dev/power/autosuspend_delay_ms" ] && echo -1 > "$dev/power/autosuspend_delay_ms" 2>/dev/null || true
    fi
done

exit 0
