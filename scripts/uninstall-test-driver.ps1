param(
    [string]$DeviceInstanceId = "HID\SYNA2BA6&COL02\5&3A453571&0&0001",
    [string]$PackageDirectory = (Join-Path $PSScriptRoot "..\build\driver\x64\Release"),
    [switch]$DisableTestSigning
)

$ErrorActionPreference = "Stop"
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "Run this script from an elevated PowerShell window."
}

$enumOutput = (& pnputil.exe /enum-drivers /format csv 2>&1) -join "`n"
$driverRows = $enumOutput | ConvertFrom-Csv
$publishedDrivers = $driverRows |
    Where-Object { $_.OriginalName -eq "ptpgesturefilter.inf" } |
    Select-Object -ExpandProperty DriverName -Unique
if (-not $publishedDrivers) {
    Write-Warning "PtpGestureFilter.inf was not found in the Driver Store."
} else {
    foreach ($driverName in $publishedDrivers) {
        Write-Host "Removing $driverName"
        & pnputil.exe /delete-driver $driverName /uninstall /force
        if ($LASTEXITCODE -ne 0) {
            Write-Warning "Failed to remove $driverName."
        }
    }
}

$device = Get-PnpDevice -InstanceId $DeviceInstanceId -ErrorAction SilentlyContinue
if ($device) {
    & pnputil.exe /restart-device $DeviceInstanceId
}

$service = Get-Service -Name PtpGestureFilter -ErrorAction SilentlyContinue
if ($service) {
    & sc.exe delete PtpGestureFilter | Out-Null
}

if ($DisableTestSigning) {
    & bcdedit.exe /set testsigning off
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to disable test signing."
    }

    $certificatePath = Join-Path ([IO.Path]::GetFullPath($PackageDirectory)) "PtpGestureFilter.cer"
    if (Test-Path -LiteralPath $certificatePath) {
        $thumbprint = (Get-PfxCertificate -FilePath $certificatePath).Thumbprint
        foreach ($store in @("Root", "TrustedPublisher")) {
            Get-ChildItem "Cert:\LocalMachine\$store" |
                Where-Object Thumbprint -eq $thumbprint |
                Remove-Item -Force
        }
    }

    Write-Host "Test signing disabled. Reboot to apply."
}

Write-Host "Driver removal attempted. Verify that one-, two-, and three-finger input still work."

