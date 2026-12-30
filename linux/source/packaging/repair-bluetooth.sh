#!/usr/bin/env bash
# Compatibility entry point: the real work lives in bt-admin-helper.sh.
set -euo pipefail

if [ "${EUID:-$(id -u)}" -ne 0 ]; then
    exec pkexec "$0" "$@"
fi

helper="$(dirname "$0")/bt-admin-helper.sh"
if [ -x "$helper" ]; then
    exec "$helper" restart
fi

exec /usr/sbin/rfkill unblock bluetooth || true
systemctl restart bluetooth || true
bluetoothctl power on || true
