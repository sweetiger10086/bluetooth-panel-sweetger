# 蓝牙快控 Sweetiger

仿 Windows 11 质感的托盘蓝牙面板，专门针对 Linux（Debian 13 / amd64）与 Windows 10 及更早版本的蓝牙模块做了适配与交互优化。

本项目源于解决系统自带蓝牙扫描大量重复串口设备（MAGIC-UART 等）以及难以搜索到蓝牙鼠标的问题。界面与文档目前仅提供中文。

## 功能

- 常驻系统托盘，一键拉起蓝牙面板
- 扫描、配对、连接、断开蓝牙设备
- 过滤大量重复的串口 / 未命名 BLE 设备
- 蓝牙开关与系统状态保持一致
- 开机自启
- 辅助排查与修复蓝牙栈、驱动相关问题

## 版本与下载

| 平台 | 版本 | 安装包 |
| --- | --- | --- |
| Linux（Debian 13 / amd64） | v1.4 | [`linux/bluetooth-panel-sweetger_1.4_amd64.deb`](linux/bluetooth-panel-sweetger_1.4_amd64.deb) |
| Windows（Win10 及更早版本） | v1.0 | [`windows/BluetoothPanel-Setup-1.0.exe`](windows/BluetoothPanel-Setup-1.0.exe) |

### Linux 安装

```bash
cd linux
sudo apt install ./bluetooth-panel-sweetger_1.4_amd64.deb
# 或者
bash install.sh
```

安装后从应用菜单启动“蓝牙快控 Sweetger”，或运行 `bluetooth-panel-sweetger`。

Linux 版 v1.4 使用 Qt 6 Widgets + 原生 C++，从 v1.1 起直接使用 BlueZ 的 `org.bluez` 系统 D-Bus 接口，与系统蓝牙面板、Blueman、bluetoothctl 共用同一份状态。详细更新内容见 [`linux/README.txt`](linux/README.txt)。

### Windows 安装

双击 [`windows/BluetoothPanel-Setup-1.0.exe`](windows/BluetoothPanel-Setup-1.0.exe) 即可安装。安装程序为当前用户安装，不需要管理员权限，安装到 `%LOCALAPPDATA%\Programs\BluetoothPanel`。详细说明见 [`windows/README.txt`](windows/README.txt)。

## 校验

发布包 SHA-256：

- Linux `bluetooth-panel-sweetger_1.4_amd64.deb`：`D14F3092B0883822FAA7CCAF640AD17AD14F916A7C2009FE438F72601BDAB625`
- Windows `BluetoothPanel-Setup-1.0.exe`：`134F9F4590189F653285A58956FBA7B45A57F96972B3646498166867718F5730`

原始校验文件保存在 [`linux/SHA256.txt`](linux/SHA256.txt) 与 [`windows/SHA256.txt`](windows/SHA256.txt)。

## 仓库结构

- `linux/`：Linux v1.4 安装包、安装脚本、预览图、README 与完整源码（`linux/source/`）
- `windows/`：Windows v1.0 安装包、预览图、README 与完整源码（`windows/source/`）

## 项目看板

GitHub Project：[在Linux&Win10以下版本的蓝牙模块优化](https://github.com/users/sweetiger10086/projects/1)

## 旧版源码仓库

早期单文件版本保留在 [sweetiger10086/-_sweetger](https://github.com/sweetiger10086/-_sweetger)，本仓库包含最新的完整源码与发布包。
