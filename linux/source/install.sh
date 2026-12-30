#!/usr/bin/env bash
set -e

cd "$(dirname "$0")"

DEB="bluetooth-panel-sweetger_1.4_amd64.deb"
if [ ! -f "$DEB" ]; then
    echo "未找到 $DEB，请先运行 build-deb.sh 或使用发布包" >&2
    exit 1
fi

if command -v apt-get >/dev/null 2>&1; then
    sudo apt-get install -y "./$DEB"
else
    sudo dpkg -i "$DEB"
    sudo apt-get -f install -y
fi

echo
echo "安装完成（v1.4）。"
echo "从应用菜单启动“蓝牙快控 Sweetger”，或运行："
echo "  bluetooth-panel-sweetger"
echo
echo "如果托盘没有图标，请确认会话支持 StatusNotifier / XEmbed 托盘。"
echo "Cinnamon 下本插件默认会隐藏 Blueman 托盘图标，只保留一个蓝牙图标。"
