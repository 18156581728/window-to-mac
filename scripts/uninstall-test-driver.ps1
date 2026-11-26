param(
    [string]$DeviceInstanceId = "HID\SYNA2BA6&COL02\5&3A453571&0&0001",
    [switch]$DisableTestSigning
)

$ErrorActionPreference = "Stop"
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "Run this script from an elevated PowerShell window."
}

$publishedDrivers = Get-WindowsDriver -Online -All |
    Where-Object { $_.Driver -eq "PtpGestureFilter.inf" }
if (-not $publishedDrivers) {
    Write-Warning "PtpGestureFilter.inf was not found in the Driver Store."
} else {
    foreach ($driver in $publishedDrivers) {
        Write-Host "Removing $($driver.OriginalFileName)"
        & pnputil.exe /delete-driver $driver.OriginalFileName /uninstall /force
        if ($LASTEXITCODE -ne 0) {
            Write-Warning "Failed to remove $($driver.OriginalFileName)."
        }
    }
}

$device = Get-PnpDevice -InstanceId $DeviceInstanceId -ErrorAction SilentlyContinue
if ($device) {
    & pnputil.exe /restart-device $DeviceInstanceId
}

if ($DisableTestSigning) {
    & bcdedit.exe /set testsigning off
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to disable test signing."
    }
    Write-Host "Test signing disabled. Reboot to apply."
}

Write-Host "Driver removal attempted. Verify that one-, two-, and three-finger input still work."

