param(
    [string]$PackageDirectory = (Join-Path $PSScriptRoot "..\build\driver\x64\Debug"),
    [string]$DeviceInstanceId = "HID\SYNA2BA6&COL02\5&3A453571&0&0001"
)

$ErrorActionPreference = "Stop"
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "Run this script from an elevated PowerShell window."
}

$packageDirectory = [IO.Path]::GetFullPath($PackageDirectory)
$infPath = Join-Path $packageDirectory "PtpGestureFilter.inf"
$certificatePath = Join-Path $packageDirectory "PtpGestureFilter.cer"
$driverProbe = Join-Path $PSScriptRoot "..\build\dev\gesture_driver_probe.exe"
if (-not (Test-Path -LiteralPath $infPath) -or
    -not (Test-Path -LiteralPath $certificatePath)) {
    throw "Driver package is incomplete. Run scripts\build-driver.ps1 first."
}

$bootConfiguration = (& bcdedit.exe /enum "{current}" 2>&1) -join "`n"
if ($bootConfiguration -notmatch "(?im)^testsigning\s+Yes\s*$") {
    throw "Test signing is not active. Run prepare-test-signing.ps1, disable Secure Boot if needed, and reboot."
}

$certificate = Get-PfxCertificate -FilePath $certificatePath
foreach ($store in @("Root", "TrustedPublisher")) {
    $path = "Cert:\LocalMachine\$store"
    if (-not (Get-ChildItem $path | Where-Object Thumbprint -eq $certificate.Thumbprint)) {
        Import-Certificate -FilePath $certificatePath -CertStoreLocation $path | Out-Null
    }
}

$installOutput = & pnputil.exe /add-driver $infPath /install 2>&1
$installOutput | Write-Host
if ($LASTEXITCODE -eq 3010) {
    Write-Warning "Driver package was installed, but Windows requires a reboot before the filter can attach."
    Write-Host "Reboot Windows, then run install-test-driver.ps1 again or run gesture_driver_probe.exe."
    exit 3010
}
if ($LASTEXITCODE -ne 0) {
    throw "pnputil failed with exit code $LASTEXITCODE."
}

$device = Get-PnpDevice -InstanceId $DeviceInstanceId -ErrorAction SilentlyContinue
if ($device) {
    & pnputil.exe /restart-device $DeviceInstanceId
    if ($LASTEXITCODE -ne 0) {
        Write-Warning "Device restart failed. A reboot may be required."
    }
} else {
    Write-Warning "Target touchpad instance was not found: $DeviceInstanceId"
}

if (Test-Path -LiteralPath $driverProbe) {
    & $driverProbe
}

Write-Host "Driver installation attempted. Review the probe output before enabling custom gestures."

