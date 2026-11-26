param(
    [string]$LogPath = (Join-Path $PSScriptRoot "..\build\driver-toolchain-install.log")
)

$ErrorActionPreference = "Stop"
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "This script must run from an elevated PowerShell process."
}

$logDirectory = Split-Path -Parent ([IO.Path]::GetFullPath($LogPath))
New-Item -ItemType Directory -Path $logDirectory -Force | Out-Null
Start-Transcript -LiteralPath $LogPath -Force | Out-Null

try {
    Write-Host "Updating winget sources..."
    & winget source update

    Write-Host "Installing Visual Studio 2022 Build Tools with C++ and Windows 11 SDK 26100..."
    $vsOverride = "--wait --quiet --norestart " +
        "--add Microsoft.VisualStudio.Workload.VCTools " +
        "--includeRecommended " +
        "--add Microsoft.VisualStudio.Component.Windows11SDK.26100"
    & winget install `
        --id Microsoft.VisualStudio.2022.BuildTools `
        -e `
        --source winget `
        --silent `
        --accept-package-agreements `
        --accept-source-agreements `
        --override $vsOverride
    if ($LASTEXITCODE -ne 0) {
        throw "Visual Studio Build Tools installation failed with exit code $LASTEXITCODE."
    }

    Write-Host "Adding WDK build component and Spectre mitigation libraries..."
    $setup = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\setup.exe"
    $installPath = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools"
    $modifyArguments =
        "modify --installPath `"$installPath`" " +
        "--add Component.Microsoft.Windows.DriverKit.BuildTools " +
        "--add Microsoft.VisualStudio.Component.VC.Runtimes.x86.x64.Spectre " +
        "--quiet --norestart"
    $modifyProcess = Start-Process `
        -FilePath $setup `
        -ArgumentList $modifyArguments `
        -Wait `
        -PassThru `
        -Verb RunAs
    if ($modifyProcess.ExitCode -ne 0) {
        throw "Visual Studio driver component installation failed with exit code $($modifyProcess.ExitCode)."
    }

    Write-Host "Installing Windows Driver Kit 10.0.26100..."
    & winget install `
        --id Microsoft.WindowsWDK.10.0.26100 `
        -e `
        --source winget `
        --silent `
        --accept-package-agreements `
        --accept-source-agreements
    if ($LASTEXITCODE -ne 0) {
        throw "WDK installation failed with exit code $LASTEXITCODE."
    }

    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path -LiteralPath $vswhere)) {
        throw "vswhere.exe was not found after Visual Studio installation."
    }

    Write-Host "Installed Visual Studio products:"
    & $vswhere -all -products * -format json

    $sdkInclude = Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10\Include\10.0.26100.0"
    $wdkInclude = Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10\Include\wdf\kmdf\1.15"
    if (-not (Test-Path -LiteralPath $sdkInclude)) {
        throw "Windows SDK include directory was not installed: $sdkInclude"
    }
    if (-not (Test-Path -LiteralPath $wdkInclude)) {
        throw "WDK kernel include directory was not installed: $wdkInclude"
    }

    Write-Host "Driver toolchain installation completed."
}
finally {
    Stop-Transcript | Out-Null
}

