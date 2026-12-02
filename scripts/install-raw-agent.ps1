param(
    [string]$SourceExe,
    [switch]$OpenSettings,
    [switch]$ShowInstallMessage
)

$ErrorActionPreference = "Stop"

$projectRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($SourceExe)) {
    $sourceExe = Join-Path $projectRoot "build\dev\gesture_agent.exe"
}
else {
    $sourceExe = [IO.Path]::GetFullPath($SourceExe)
}
if (-not (Test-Path -LiteralPath $sourceExe)) {
    throw "Agent binary not found at $sourceExe. Run .\scripts\build.ps1 -Configuration Release first."
}

$targetDir = Join-Path $env:LOCALAPPDATA "PtpGestureAgent"
$targetExe = Join-Path $targetDir "gesture_agent.exe"
$logPath = Join-Path $targetDir "agent.log"
$startupFolder = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs\Startup"
$legacyStartupShortcut = Join-Path $startupFolder "PTP Gesture Agent.lnk"
$settingsShortcut = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs\PTP 四指手势.lnk"
$uninstallShortcut = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs\卸载 PTP 四指手势.lnk"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
$startupApprovedRunKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run"

Get-Process -Name gesture_agent,gesture_raw_input_agent -ErrorAction SilentlyContinue |
    Stop-Process -Force

New-Item -ItemType Directory -Path $targetDir -Force | Out-Null
Copy-Item -LiteralPath $sourceExe -Destination $targetExe -Force

$uninstallerSources = @(
    @{
        Source = (Join-Path $PSScriptRoot "uninstall.ps1")
        Target = (Join-Path $targetDir "uninstall.ps1")
    },
    @{
        Source = (Join-Path $PSScriptRoot "uninstall.cmd")
        Target = (Join-Path $targetDir "uninstall.cmd")
    },
    @{
        Source = (Join-Path (Split-Path -Parent $PSScriptRoot) "packaging\uninstall.ps1")
        Target = (Join-Path $targetDir "uninstall.ps1")
    },
    @{
        Source = (Join-Path (Split-Path -Parent $PSScriptRoot) "packaging\uninstall.cmd")
        Target = (Join-Path $targetDir "uninstall.cmd")
    }
)
foreach ($uninstaller in $uninstallerSources) {
    if (Test-Path -LiteralPath $uninstaller.Source) {
        Copy-Item -LiteralPath $uninstaller.Source -Destination $uninstaller.Target -Force
    }
}

$legacyFiles = @(
    (Join-Path $targetDir "gesture_raw_input_agent.exe"),
    (Join-Path $targetDir "run-agent.vbs")
)
foreach ($legacyFile in $legacyFiles) {
    if (Test-Path -LiteralPath $legacyFile) {
        Remove-Item -LiteralPath $legacyFile -Force
    }
}

$shell = New-Object -ComObject WScript.Shell
if (Test-Path -LiteralPath $settingsShortcut) {
    Remove-Item -LiteralPath $settingsShortcut -Force
}
$shortcut = $shell.CreateShortcut($settingsShortcut)
$shortcut.TargetPath = $targetExe
$shortcut.Arguments = ""
$shortcut.WorkingDirectory = $targetDir
$shortcut.IconLocation = "$targetExe,0"
$shortcut.Description = "四指手势设置"
$shortcut.Save()

if (Test-Path -LiteralPath (Join-Path $targetDir "uninstall.cmd")) {
    if (Test-Path -LiteralPath $uninstallShortcut) {
        Remove-Item -LiteralPath $uninstallShortcut -Force
    }
    $uninstall = $shell.CreateShortcut($uninstallShortcut)
    $uninstall.TargetPath = Join-Path $targetDir "uninstall.cmd"
    $uninstall.WorkingDirectory = $targetDir
    $uninstall.IconLocation = "$targetExe,0"
    $uninstall.Description = "卸载 PTP 四指手势"
    $uninstall.Save()
}

$iconCacheTool = Join-Path $env:SystemRoot "System32\ie4uinit.exe"
if (Test-Path -LiteralPath $iconCacheTool) {
    Start-Process -FilePath $iconCacheTool -ArgumentList "-show" -WindowStyle Hidden
}

Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class GestureShellRefresh {
    [DllImport("shell32.dll", CharSet = CharSet.Unicode)]
    public static extern void SHChangeNotify(uint eventId, uint flags, string item1, IntPtr item2);
}
'@
[GestureShellRefresh]::SHChangeNotify(0x00002000, 0x0005, $targetExe, [IntPtr]::Zero)
[GestureShellRefresh]::SHChangeNotify(0x08000000, 0x0000, $null, [IntPtr]::Zero)

New-Item -Path $runKey -Force | Out-Null
$runCommand = "`"$targetExe`" --background"
New-ItemProperty -Path $runKey -Name "PtpGestureAgent" -Value $runCommand -PropertyType String -Force | Out-Null
Remove-ItemProperty -Path $startupApprovedRunKey -Name "PtpGestureAgent" -ErrorAction SilentlyContinue

$registeredCommand = (Get-ItemProperty -Path $runKey -Name "PtpGestureAgent" -ErrorAction Stop).PtpGestureAgent
if ($registeredCommand -cne $runCommand) {
    throw "Failed to register Windows login auto-start."
}

if (Test-Path -LiteralPath $legacyStartupShortcut) {
    Remove-Item -LiteralPath $legacyStartupShortcut -Force
}

Start-Process `
    -FilePath $targetExe `
    -ArgumentList "--background --log `"$logPath`"" `
    -WorkingDirectory $targetDir

Write-Host "Installed to: $targetDir"
Write-Host "Log: $logPath"
Write-Host "Settings shortcut: $settingsShortcut"
Write-Host "Auto-start: HKCU Run"
Write-Host "Open the settings shortcut to enable gestures or verify the window overview."
Write-Host "Uninstall with: .\scripts\uninstall-agent.ps1"

if ($ShowInstallMessage) {
    $message = "Window to Mac 已安装完成。`n`n" +
        "接下来请把 Windows 原生四指手势设为: 无`n" +
        "设置 > 蓝牙和设备 > 触摸板 > 三指和四指手势。`n`n" +
        "点击确定后将打开手势设置。"
    $shell.Popup($message, 0, "Window to Mac 安装完成", 64) | Out-Null
}

if ($OpenSettings) {
    Start-Sleep -Milliseconds 700
    Start-Process `
        -FilePath $targetExe `
        -ArgumentList "--settings" `
        -WorkingDirectory $targetDir
}
