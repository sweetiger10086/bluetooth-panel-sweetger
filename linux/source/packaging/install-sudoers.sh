#!/usr/bin/env bash
# Grant one desktop user passwordless access to the root-owned Bluetooth
# helper only.  The GUI binary itself is never granted root.
set -euo pipefail

user="${1:-${SUDO_USER:-$USER}}"
helper="/usr/lib/bluetooth-panel-sweetger/bt-admin-helper.sh"

if [ "${EUID:-$(id -u)}" -ne 0 ]; then
    exec sudo "$0" "$@"
fi

if ! id "$user" >/dev/null 2>&1; then
    echo "用户不存在: $user" >&2
    exit 1
fi
if [ ! -x "$helper" ]; then
    echo "未找到辅助脚本: $helper（请先安装 bluetooth-panel-sweetger）" >&2
    exit 1
fi

target="/etc/sudoers.d/bluetooth-panel-sweetger"
tmp="$(mktemp)"
trap 'rm -f "$tmp"' EXIT
cat > "$tmp" <<EOF
# Bluetooth Panel Sweetger: passwordless access to the root-owned helper only.
$user ALL=(root) NOPASSWD: $helper
EOF

install -m 0440 -o root -g root "$tmp" "$target"
if ! visudo -cf "$target" >/dev/null; then
    rm -f "$target"
    echo "sudoers 校验失败，已回滚" >&2
    exit 1
fi

echo "已授权: $user -> $helper (NOPASSWD)"
echo "验证: sudo -n $helper power-on"
