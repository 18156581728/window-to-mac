param(
    [string]$PackageDirectory = (Join-Path $PSScriptRoot "..\build\driver\x64\Debug")
)

$ErrorActionPreference = "Stop"
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "Run this script from an elevated PowerShell window."
}

$packageDirectory = [IO.Path]::GetFullPath($PackageDirectory)
$certificatePath = Join-Path $packageDirectory "PtpGestureFilter.cer"
if (-not (Test-Path -LiteralPath $certificatePath)) {
    throw "Test certificate not found: $certificatePath"
}

$secureBoot = $false
try {
    $secureBoot = Confirm-SecureBootUEFI
} catch {
    Write-Warning "Unable to query Secure Boot: $($_.Exception.Message)"
}
if ($secureBoot) {
    throw "Secure Boot is enabled. Disable Secure Boot in firmware setup before running this script."
}

$certificate = Get-PfxCertificate -FilePath $certificatePath
foreach ($store in @("Root", "TrustedPublisher")) {
    $path = "Cert:\LocalMachine\$store"
    if (-not (Get-ChildItem $path | Where-Object Thumbprint -eq $certificate.Thumbprint)) {
        Import-Certificate -FilePath $certificatePath -CertStoreLocation $path | Out-Null
        Write-Host "Imported test certificate into LocalMachine\$store."
    }
}

& bcdedit.exe /set testsigning on
if ($LASTEXITCODE -ne 0) {
    throw "Failed to enable test signing."
}

Write-Host ""
Write-Host "Test signing is enabled in the boot configuration."
Write-Host "Reboot Windows, then run scripts\install-test-driver.ps1 from an elevated PowerShell."
Write-Host "No reboot has been performed by this script."

