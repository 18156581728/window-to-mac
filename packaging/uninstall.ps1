$ErrorActionPreference = "Stop"

$targetDir = Join-Path $env:LOCALAPPDATA "PtpGestureAgent"
$startupFolder = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs"
$settingsShortcut = Join-Path $startupFolder "PTP 四指手势.lnk"
$uninstallShortcut = Join-Path $startupFolder "卸载 PTP 四指手势.lnk"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
$startupApprovedRunKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run"

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class WindowToMacUninstallNative {
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindow(string className, string windowName);
    [DllImport("user32.dll")]
    public static extern bool PostMessage(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
}
"@

$hostWindow = [WindowToMacUninstallNative]::FindWindow(
    "PtpGestureAgentHostWindow",
    $null)
if ($hostWindow -ne [IntPtr]::Zero) {
    [WindowToMacUninstallNative]::PostMessage(
        $hostWindow,
        0x0010,
        [IntPtr]::Zero,
        [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 700
}
Get-Process -Name gesture_agent,gesture_raw_input_agent -ErrorAction SilentlyContinue |
    ForEach-Object {
        try {
            Stop-Process -Id $_.Id -Force -ErrorAction Stop
        }
        catch {
            # The scheduled cleanup below retries after the process exits.
        }
    }
$remainingProcesses = @(
    Get-Process -Name gesture_agent,gesture_raw_input_agent -ErrorAction SilentlyContinue
)

foreach ($shortcut in @($settingsShortcut, $uninstallShortcut)) {
    if (Test-Path -LiteralPath $shortcut) {
        Remove-Item -LiteralPath $shortcut -Force
    }
}

Remove-ItemProperty -Path $runKey -Name "PtpGestureAgent" -ErrorAction SilentlyContinue
Remove-ItemProperty -Path $startupApprovedRunKey -Name "PtpGestureAgent" -ErrorAction SilentlyContinue

$shell = New-Object -ComObject WScript.Shell
$message = if ($remainingProcesses.Count -gt 0) {
    "启动项、开始菜单入口和自启记录已移除。`n`n" +
        "后台进程仍在运行，请右键托盘图标并选择退出。`n" +
        "进程退出后，安装目录会自动清理。"
}
else {
    "PTP 四指手势已卸载。`n`nWindows 原生触摸板设置不会被修改。"
}
$shell.Popup($message, 0, "Window to Mac 卸载完成", 64) | Out-Null

$escapedTarget = $targetDir.Replace("'", "''")
$removeCommand = @"
Start-Sleep -Milliseconds 900
`$deadline = (Get-Date).AddMinutes(5)
while ((Test-Path -LiteralPath '$escapedTarget') -and (Get-Date) -lt `$deadline) {
    try {
        Remove-Item -LiteralPath '$escapedTarget' -Recurse -Force -ErrorAction Stop
    }
    catch {
        Start-Sleep -Milliseconds 500
    }
}
"@
$encoded = [Convert]::ToBase64String(
    [Text.Encoding]::Unicode.GetBytes($removeCommand))
$powershell = Join-Path $env:SystemRoot "System32\WindowsPowerShell\v1.0\powershell.exe"
Start-Process `
    -FilePath $powershell `
    -ArgumentList "-NoProfile -WindowStyle Hidden -EncodedCommand $encoded" `
    -WindowStyle Hidden
