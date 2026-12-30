#requires -Version 5.1
[CmdletBinding()]
param(
    [switch]$NoPause
)

$ErrorActionPreference = 'Continue'
$script:HadError = $false

function Write-Step([string]$Text) {
    Write-Host ""
    Write-Host "==> $Text" -ForegroundColor Cyan
}

function Test-Admin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    $p = New-Object Security.Principal.WindowsPrincipal($id)
    return $p.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

if (-not (Test-Admin)) {
    Write-Host "此修复需要管理员权限，正在请求提升..." -ForegroundColor Yellow
    $arg = '-NoProfile -ExecutionPolicy Bypass -File "' + $PSCommandPath + '"'
    try {
        Start-Process -FilePath powershell.exe -Verb RunAs -ArgumentList $arg
    } catch {
        Write-Host "无法请求管理员权限：$($_.Exception.Message)" -ForegroundColor Red
        if (-not $NoPause) { Read-Host "按 Enter 关闭" }
    }
    exit
}

$log = Join-Path $env:TEMP 'BluetoothPanel-Repair.log'
try { Start-Transcript -Path $log -Append -Force | Out-Null } catch {}

Write-Host "蓝牙问题修复 / Bluetooth Repair" -ForegroundColor Green
Write-Host "适配: Windows 10 + Intel AX210（其他蓝牙网卡同样安全）"
Write-Host "日志: $log"

Write-Step "1/6 关闭快速启动（避免关机后蓝牙控制器未完全复位）"
try {
    $powerKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power'
    Set-ItemProperty -Path $powerKey -Name HiberbootEnabled -Value 0 -Type DWord -ErrorAction Stop
    Write-Host "已关闭快速启动。下次完整关机后蓝牙控制器会重新初始化。"
} catch {
    $script:HadError = $true
    Write-Host "设置失败：$($_.Exception.Message)" -ForegroundColor Yellow
}

Write-Step "2/6 将蓝牙支持服务设为自动启动"
try {
    Set-Service -Name bthserv -StartupType Automatic -ErrorAction Stop
    Write-Host "Bluetooth Support Service (bthserv) -> Automatic"
} catch {
    $script:HadError = $true
    Write-Host "设置失败：$($_.Exception.Message)" -ForegroundColor Yellow
}

Write-Step "3/6 停止蓝牙相关服务"
foreach ($name in @('BthAvctpSvc', 'BTAGService', 'bthserv')) {
    try {
        $svc = Get-Service -Name $name -ErrorAction Stop
        if ($svc.Status -ne 'Stopped') {
            Stop-Service -Name $name -Force -ErrorAction Stop
            Write-Host "已停止 $name"
        } else {
            Write-Host "$name 已经是停止状态"
        }
    } catch {
        Write-Host "跳过 $name：$($_.Exception.Message)" -ForegroundColor DarkYellow
    }
}

Write-Step "4/6 关闭蓝牙 USB 设备的省电/选择性挂起"
try {
    $dev = Get-PnpDevice -Class Bluetooth -PresentOnly -ErrorAction Stop |
        Where-Object { $_.InstanceId -like 'USB\*' -and $_.FriendlyName -match 'Bluetooth|蓝牙' } |
        Select-Object -First 1
    if (-not $dev) {
        Write-Host "未找到 USB 蓝牙设备节点。" -ForegroundColor Yellow
    } else {
        Write-Host "设备: $($dev.FriendlyName)"
        Write-Host "实例: $($dev.InstanceId)"
        $params = "HKLM:\SYSTEM\CurrentControlSet\Enum\$($dev.InstanceId)\Device Parameters"
        if (Test-Path $params) {
            foreach ($v in @('SelectiveSuspendEnabled', 'EnhancedPowerManagementEnabled', 'AllowIdleIrpInD3')) {
                try {
                    New-ItemProperty -Path $params -Name $v -Value 0 -PropertyType DWord -Force -ErrorAction Stop | Out-Null
                    Write-Host "已设置 $v = 0"
                } catch {
                    Write-Host "无法设置 $v：$($_.Exception.Message)" -ForegroundColor DarkYellow
                }
            }
        } else {
            Write-Host "设备参数注册表路径不存在，跳过。" -ForegroundColor DarkYellow
        }

        # Also clear the WMI "allow the computer to turn off this device" flag when present.
        try {
            $wmi = Get-CimInstance -Namespace root\wmi -ClassName MSPower_DeviceEnable -ErrorAction Stop |
                Where-Object { $_.InstanceName -like "$($dev.InstanceId)*" }
            foreach ($item in @($wmi)) {
                $item.Enable = $false
                Set-CimInstance -InputObject $item -ErrorAction Stop
                Write-Host "已关闭 WMI 设备省电: $($item.InstanceName)"
            }
        } catch {
            Write-Host "WMI 省电项跳过：$($_.Exception.Message)" -ForegroundColor DarkYellow
        }
    }
} catch {
    $script:HadError = $true
    Write-Host "处理 USB 设备时出错：$($_.Exception.Message)" -ForegroundColor Yellow
}

Write-Step "5/6 重启蓝牙服务并重新扫描设备"
foreach ($name in @('bthserv', 'BTAGService', 'BthAvctpSvc')) {
    try {
        Start-Service -Name $name -ErrorAction Stop
        Write-Host "已启动 $name"
    } catch {
        Write-Host "启动 $name 失败：$($_.Exception.Message)" -ForegroundColor Yellow
    }
}
try {
    & pnputil.exe /scan-devices 2>&1 | Out-Host
} catch {
    Write-Host "pnputil 扫描跳过：$($_.Exception.Message)" -ForegroundColor DarkYellow
}

Write-Step "6/6 检查驱动与无线电状态"
try {
    Get-PnpDevice -Class Bluetooth -PresentOnly |
        Select-Object Status, FriendlyName, InstanceId |
        Format-Table -AutoSize | Out-Host
} catch {}
try {
    $radio = Get-CimInstance -Namespace root\wmi -ClassName MSRadios -ErrorAction SilentlyContinue
    if ($radio) { $radio | Format-Table -AutoSize | Out-Host }
} catch {}

Write-Host ""
if ($script:HadError) {
    Write-Host "修复已执行，但有部分步骤未成功；请查看上方提示。" -ForegroundColor Yellow
} else {
    Write-Host "修复步骤已完成。" -ForegroundColor Green
}
Write-Host "建议：现在进行一次【开始菜单 -> 电源 -> 关机】，再开机；不要使用“重启”代替完整关机。"
Write-Host "如果仍然出现配对失败，请从 Intel 官网重新安装对应无线网卡的 Bluetooth 驱动，并检查天线连接。"
Write-Host "日志已保存到: $log"

try { Stop-Transcript | Out-Null } catch {}
if (-not $NoPause) {
    Write-Host ""
    Read-Host "按 Enter 关闭此窗口"
}
