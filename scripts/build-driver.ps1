param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug",
    [switch]$Minimal
)

$ErrorActionPreference = "Stop"
$projectRoot = Split-Path -Parent $PSScriptRoot
$buildToolsRoot = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
$msbuild = Join-Path $buildToolsRoot "MSBuild\Current\Bin\MSBuild.exe"
$solution = Join-Path $projectRoot "driver\PtpGestureFilter\PtpGestureFilter.sln"
$windowsKitsRoot = Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10"
$inf2cat = Join-Path $windowsKitsRoot "bin\10.0.26100.0\x86\Inf2Cat.exe"
$infverif = Join-Path $windowsKitsRoot "Tools\10.0.26100.0\x64\InfVerif.exe"
$apiValidator = Join-Path $windowsKitsRoot "bin\10.0.26100.0\x64\ApiValidator.exe"
$universalDdiXml = Join-Path $windowsKitsRoot "build\10.0.26100.0\universalDDIs\x64\UniversalDDIs.xml"
$signtool = Join-Path $windowsKitsRoot "bin\10.0.26100.0\x64\signtool.exe"
$outputDirectory = Join-Path $projectRoot "build\driver\x64\$Configuration"

if (-not (Test-Path -LiteralPath $msbuild)) {
    throw "MSBuild was not found at $msbuild"
}
if (-not (Test-Path -LiteralPath (Join-Path $windowsKitsRoot "Include\wdf\kmdf\1.15\wdf.h"))) {
    throw "WDK 10.0.26100 is not installed."
}

$msbuildArguments = @(
    $solution,
    "/m",
    "/t:Rebuild",
    "/p:Configuration=$Configuration",
    "/p:Platform=x64",
    "/v:minimal"
)
if ($Minimal) {
    $msbuildArguments += "/p:PtpGestureMinimal=true"
}
& $msbuild @msbuildArguments
if ($LASTEXITCODE -ne 0) {
    throw "Driver build failed with exit code $LASTEXITCODE."
}

$outputInf = Join-Path $outputDirectory "PtpGestureFilter.inf"
& $infverif /u $outputInf
if ($LASTEXITCODE -ne 0) {
    throw "InfVerif failed with exit code $LASTEXITCODE."
}

& $apiValidator "-DriverPackagePath:$outputDirectory" "-SupportedApiXmlFiles:$universalDdiXml"
if ($LASTEXITCODE -ne 0) {
    throw "ApiValidator failed with exit code $LASTEXITCODE."
}

& $inf2cat "/driver:$outputDirectory" /os:10_X64
if ($LASTEXITCODE -ne 0) {
    throw "Inf2Cat failed with exit code $LASTEXITCODE."
}

$certificatePath = Join-Path $outputDirectory "PtpGestureFilter.cer"
$certificate = Get-PfxCertificate -FilePath $certificatePath
$catalog = Join-Path $outputDirectory "PtpGestureFilter.cat"
& $signtool sign /fd SHA256 /a /s My /sha1 $certificate.Thumbprint $catalog
if ($LASTEXITCODE -ne 0) {
    throw "Catalog signing failed with exit code $LASTEXITCODE."
}

Write-Host "Driver package: $outputDirectory"
Get-ChildItem -LiteralPath $outputDirectory |
    Select-Object Name, Length |
    Format-Table -AutoSize

