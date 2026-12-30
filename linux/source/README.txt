蓝牙快控 Sweetger — Debian 13 Linux 版 v1.4
================================================

这是 Windows 版“蓝牙快控”的 Debian 13 / amd64 移植版，使用 Qt 6 Widgets +
原生 C++ 编写。v1.1 起改为直接使用 BlueZ 的系统 D-Bus 接口（org.bluez），
与系统自带的蓝牙面板、Blueman、bluetoothctl 共用同一个蓝牙守护进程和同一份
状态，因此“插件里的开关”和“系统里的开关”完全一致。

本次 1.1 / 1.2 / 1.3 / 1.4 的主要改进
-------------------
1. 修复“只显示 MAC、不显示设备名称”
   - 旧版用 bluetoothctl 的文本输出猜名字；很多 BLE 设备没有广播名称，
     BlueZ 会把 Alias 填成 “6B-E8-92-3F-0B-F8” 这种带横线的 MAC 形式，
     旧代码把它当成名字显示出来。
   - 新版直接读取 BlueZ Device1 的 Name / Alias 属性，过滤空值、“Unknown”
     以及一切 MAC 形式（冒号或横线分隔）的伪名称；真正无名的设备只计入
     “已过滤 N 个未命名设备”，不会再出现在列表里。
2. 蓝牙开关与系统统一
   - 通过 org.bluez.Adapter1.Powered 读写，监听 PropertiesChanged；
     在系统面板、Blueman 或命令行里开关蓝牙，插件界面会在 1 秒内同步。
   - 系统关闭蓝牙时，插件可以直接把它打开；如果被 rfkill 软锁，会自动通过
     pkexec 调用 bt-admin-helper.sh 解除锁定并启动 bluetooth.service。
   - 点击“刷新/添加设备”时如果蓝牙是关闭的，会先自动打开再扫描。
3. 托盘只保留一个蓝牙图标
   - Cinnamon 上通常同时运行 Blueman 托盘和本插件，于是出现两个蓝牙图标。
   - v1.2 首次运行会自动写入 ~/.config/autostart/blueman.desktop（Hidden=true）
     并结束当前 Blueman 托盘进程；系统级文件不会被修改。
   - 托盘菜单“隐藏 Blueman 蓝牙图标（单图标）”可随时取消，取消后 Blueman
     图标立即恢复，下次登录也恢复。
4. 更完整的设备控制
   - 连接 / 断开、配对、重新配对、忽略设备（解除配对）。
   - 注册 BlueZ Pairing Agent（NoInputNoOutput），常见的 Just Works 设备
     无需再打开系统设置即可完成配对。
   - 设备行右键菜单提供上述操作；列表超过 3 个设备时可用滚轮翻页。
   - 托盘“设备”子菜单可直接连接/断开最近设备。
   - 新增“允许被发现”开关（org.bluez.Adapter1.Discoverable）。
5. 过滤冗余的蓝牙串口
   - 很多 BLE 串口模块（如 MAGIC-UART、HC-05/06、HM-10）没有标准外设
     类型，旧版会把同一类模块的多个 MAC 全部列出来。
   - v1.2 按名称关键字与 BlueZ UUID（SPP 0x1101、Nordic UART、HM-10）
     识别串口设备，默认隐藏未配对/未连接的串口条目，并在“附近设备”
     下方显示已过滤数量。
   - 已配对或已连接的串口设备仍然显示，避免影响正在使用的设备。
   - 托盘菜单“隐藏蓝牙串口设备（UART/SPP）”可随时关闭过滤、显示全部。
6. 其他
   - 免密 sudo：安装时自动只对 root 所有的修复辅助脚本授予 NOPASSWD，GUI 本身不以 root 运行。
   - 单实例：重复启动只会打开已有面板，不会产生第二个托盘图标。
   - 蓝牙关闭 / 适配器不可用时界面有明确提示，并可直接点“修复”。

安装
----
在 Debian 13 终端中进入本目录，执行其一：

    sudo apt install ./bluetooth-panel-sweetger_1.4_amd64.deb
    bash install.sh

安装后从应用菜单启动“蓝牙快控 Sweetger”，或运行：

    bluetooth-panel-sweetger

免密 sudo 修复（安装时自动）
------------------------
安装包 postinst 会自动创建 /etc/sudoers.d/bluetooth-panel-sweetger，
优先授权给通过 sudo/apt 安装的用户（SUDO_USER），否则授权给 bluetooth 组。
规则只允许以 root 运行 root 所有的
/usr/lib/bluetooth-panel-sweetger/bt-admin-helper.sh；GUI 本身不以 root 运行。
“修复”按钮会先尝试 sudo -n，失败才退回 pkexec。
验证：

    sudo -n /usr/lib/bluetooth-panel-sweetger/bt-admin-helper.sh power-on

若规则丢失，可手动重建：

    sudo /usr/lib/bluetooth-panel-sweetger/install-sudoers.sh $USER

依赖
----
- Qt 6 Widgets + Qt 6 DBus（libqt6widgets6t64 / libqt6dbus6t64 等）
- Qt 6 平台插件（qt6-qpa-plugins）
- BlueZ 5.5x+（Debian 13 自带 5.82）
- rfkill（解除软锁）
- fonts-wqy-microhei 或 fonts-noto-cjk（中文显示）
- 可选：sudo NOPASSWD 规则，或 pkexec + 一个 polkit 认证代理
  （仅“修复/解除 rfkill”需要）。Cinnamon 可安装 mate-polkit；GNOME 用 policykit-1-gnome。

从源码构建
----------
    sudo apt install build-essential cmake qt6-base-dev qt6-base-dev-tools dpkg-dev
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build -j$(nproc)
    ./build/bluetooth-panel-sweetger

打 .deb：

    bash build-deb.sh

命令行参数
----------
    --startup           开机自启模式：只驻留托盘，不主动弹出面板
    --no-autostart      首次运行时不自动写入自启项
    --screenshot FILE   离屏渲染一张面板 PNG（用于预览/测试）
    --dump              打印适配器与设备状态（排错用）
    --power on|off      通过 BlueZ D-Bus 开关蓝牙并打印结果
    --scan [秒数]       扫描并打印发现的命名设备（默认 10 秒）

排错
----
- 托盘没有图标：确认会话支持 StatusNotifierItem / XEmbed 托盘。
  Cinnamon 的 systray 原生支持；GNOME 需要 AppIndicator 扩展。
- 点击“修复”没有弹窗：系统缺少 polkit 认证代理。安装并运行
  mate-polkit（Cinnamon/MATE）或 policykit-1-gnome（GNOME）。
- 蓝牙被 rfkill 锁住：/usr/sbin/rfkill list 查看；插件会自动请求授权解除。
- 设备仍显示 MAC：说明设备确实没有广播名称，新版会直接隐藏它，而不是
  显示成一串 MAC。已配对/已连接的无名设备会显示为“未命名设备”。

安全说明
--------
- 主程序不联网、无遥测；所有蓝牙操作都通过本机 BlueZ 完成。
- 普通开关、扫描、配对、连接不需要 root。
- 只有解除 rfkill / 重启 bluetooth.service 会通过 pkexec 请求一次管理员授权。
- 隐藏 Blueman 只写用户目录下的自启覆盖文件，不修改 /etc。

与旧版（1.0）的差异
-------------------
- 后端由 bluetoothctl 文本解析改为 BlueZ D-Bus，设备名称、连接状态、配对
  状态均来自属性，不再依赖解析终端输出。
- 修复未命名 BLE 设备显示 MAC 的问题。
- 新增系统状态实时同步、断开/配对/忽略、可发现开关、单实例、单托盘图标。
- 界面布局保持不变，版本号 v1.4。

卸载
----
    sudo apt remove bluetooth-panel-sweetger

用户级文件：
    ~/.config/autostart/bluetooth-panel-sweetger.desktop
    ~/.config/autostart/blueman.desktop        （单图标模式的覆盖文件）

版本：1.4
