$ErrorActionPreference = "Stop"

$targetDir = Join-Path $env:LOCALAPPDATA "PtpGestureAgent"
$expectedPrefix = Join-Path $env:LOCALAPPDATA "PtpGestureAgent"
$legacyStartupShortcut = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs\Startup\PTP Gesture Agent.lnk"
$settingsShortcut = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs\PTP 四指手势.lnk"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
$startupApprovedRunKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run"

Get-Process -Name gesture_agent,gesture_raw_input_agent -ErrorAction SilentlyContinue |
    Stop-Process -Force

foreach ($shortcut in @($legacyStartupShortcut, $settingsShortcut)) {
    if (Test-Path -LiteralPath $shortcut) {
        Remove-Item -LiteralPath $shortcut -Force
        Write-Host "Removed shortcut: $shortcut"
    }
}

Remove-ItemProperty -Path $runKey -Name "PtpGestureAgent" -ErrorAction SilentlyContinue
Remove-ItemProperty -Path $startupApprovedRunKey -Name "PtpGestureAgent" -ErrorAction SilentlyContinue
if (-not (Get-ItemProperty -Path $runKey -Name "PtpGestureAgent" -ErrorAction SilentlyContinue)) {
    Write-Host "Removed auto-start registration"
}

$resolved = [IO.Path]::GetFullPath($targetDir)
$expected = [IO.Path]::GetFullPath($expectedPrefix)
if ($resolved.StartsWith($expected, [StringComparison]::OrdinalIgnoreCase) -and
    (Split-Path -Leaf $resolved) -eq "PtpGestureAgent") {
    if (Test-Path -LiteralPath $resolved) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
        Write-Host "Removed $resolved"
    }
} else {
    Write-Warning "Unexpected install path; skipping directory removal: $resolved"
}
