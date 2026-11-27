param(
    [ValidatePattern("^\d+\.\d+\.\d+([-.][0-9A-Za-z.-]+)?$")]
    [string]$Version = "0.1.0",
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",
    [string]$SourceExe,
    [string]$OutputDir = "dist"
)

$ErrorActionPreference = "Stop"
$projectRoot = Split-Path -Parent $PSScriptRoot

function Assert-PathWithinProject {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Path
    )

    $resolvedRoot = [IO.Path]::GetFullPath($projectRoot)
    $resolvedPath = [IO.Path]::GetFullPath($Path)
    if (-not $resolvedPath.StartsWith(
            $resolvedRoot + [IO.Path]::DirectorySeparatorChar,
            [StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to modify a path outside the project root: $resolvedPath"
    }
}

function Remove-GeneratedDirectory {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Path
    )

    Assert-PathWithinProject -Path $Path
    if (Test-Path -LiteralPath $Path) {
        Remove-Item -LiteralPath $Path -Recurse -Force
    }
}

function Copy-PowerShellScript {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Source,
        [Parameter(Mandatory = $true)]
        [string]$Destination
    )

    $content = [IO.File]::ReadAllText($Source, [Text.Encoding]::UTF8)
    [IO.File]::WriteAllText(
        $Destination,
        $content,
        [Text.UTF8Encoding]::new($true))
}

function Copy-CommandScript {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Source,
        [Parameter(Mandatory = $true)]
        [string]$Destination
    )

    $content = [IO.File]::ReadAllText($Source, [Text.Encoding]::UTF8)
    $content = $content -replace "`r?`n", "`r`n"
    [IO.File]::WriteAllText(
        $Destination,
        $content,
        [Text.UTF8Encoding]::new($false))
}

if ([string]::IsNullOrWhiteSpace($SourceExe)) {
    $SourceExe = Join-Path $projectRoot "build\dev\gesture_agent.exe"
}
else {
    $SourceExe = [IO.Path]::GetFullPath($SourceExe)
}
if (-not (Test-Path -LiteralPath $SourceExe)) {
    throw "Built agent not found at $SourceExe."
}

$resolvedOutput = if ([IO.Path]::IsPathRooted($OutputDir)) {
    [IO.Path]::GetFullPath($OutputDir)
}
else {
    [IO.Path]::GetFullPath((Join-Path $projectRoot $OutputDir))
}

$packageWork = Join-Path $env:TEMP "WindowToMac-build-$PID"
$stageDir = Join-Path $packageWork "package"
$launcherPath = Join-Path $projectRoot "build\dev\gesture_installer_launcher.exe"
$setupPath = Join-Path $resolvedOutput "WindowToMac-Setup.exe"
$portablePath = Join-Path $resolvedOutput "WindowToMac-Portable.zip"
$checksumPath = Join-Path $resolvedOutput "SHA256SUMS.txt"

if (Test-Path -LiteralPath $packageWork) {
    Remove-Item -LiteralPath $packageWork -Recurse -Force
}
New-Item -ItemType Directory -Path $stageDir -Force | Out-Null
New-Item -ItemType Directory -Path $resolvedOutput -Force | Out-Null

Copy-Item -LiteralPath $SourceExe -Destination (Join-Path $stageDir "gesture_agent.exe")
Copy-PowerShellScript `
    -Source (Join-Path $projectRoot "scripts\install-raw-agent.ps1") `
    -Destination (Join-Path $stageDir "install.ps1")
Copy-PowerShellScript `
    -Source (Join-Path $projectRoot "packaging\uninstall.ps1") `
    -Destination (Join-Path $stageDir "uninstall.ps1")
Copy-CommandScript `
    -Source (Join-Path $projectRoot "packaging\install.cmd") `
    -Destination (Join-Path $stageDir "install.cmd")
Copy-CommandScript `
    -Source (Join-Path $projectRoot "packaging\uninstall.cmd") `
    -Destination (Join-Path $stageDir "uninstall.cmd")
Copy-Item -LiteralPath (Join-Path $projectRoot "packaging\README.txt") -Destination $stageDir
Copy-Item -LiteralPath (Join-Path $projectRoot "LICENSE") -Destination (Join-Path $stageDir "LICENSE.txt")

if (-not (Test-Path -LiteralPath $launcherPath)) {
    throw "Installer launcher not found at $launcherPath. Run .\scripts\build.ps1 -Configuration Release first."
}

Compress-Archive -Path (Join-Path $stageDir "*") -DestinationPath $portablePath -Force

$setupStream = [IO.File]::Create($setupPath)
try {
    $launcherStream = [IO.File]::OpenRead($launcherPath)
    try {
        $launcherStream.CopyTo($setupStream)
    }
    finally {
        $launcherStream.Dispose()
    }

    $zipStream = [IO.File]::OpenRead($portablePath)
    try {
        $zipLength = $zipStream.Length
        $zipStream.CopyTo($setupStream)
    }
    finally {
        $zipStream.Dispose()
    }

    $magic = [Text.Encoding]::ASCII.GetBytes("W2MSETUP")
    $size = [BitConverter]::GetBytes([UInt64]$zipLength)
    $setupStream.Write($magic, 0, $magic.Length)
    $setupStream.Write($size, 0, $size.Length)
}
finally {
    $setupStream.Dispose()
}

$artifacts = @(
    $setupPath,
    $portablePath
)
$checksums = foreach ($artifact in $artifacts) {
    $hash = (Get-FileHash -LiteralPath $artifact -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $([IO.Path]::GetFileName($artifact))"
}
[IO.File]::WriteAllLines($checksumPath, $checksums, [Text.UTF8Encoding]::new($false))

Write-Host "Release artifacts:"
foreach ($artifact in $artifacts + $checksumPath) {
    $item = Get-Item -LiteralPath $artifact
    Write-Host ("  {0} ({1:N1} MB)" -f $item.FullName, ($item.Length / 1MB))
}

Remove-Item -LiteralPath $packageWork -Recurse -Force
