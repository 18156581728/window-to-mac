param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug",
    [switch]$Clean
)

$ErrorActionPreference = "Stop"
$projectRoot = Split-Path -Parent $PSScriptRoot

function Find-WingetTool {
    param(
        [Parameter(Mandatory = $true)]
        [string]$PackagePattern,
        [Parameter(Mandatory = $true)]
        [string]$RelativePattern
    )

    $packageRoot = Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Packages"
    $package = Get-ChildItem -LiteralPath $packageRoot -Directory -Filter $PackagePattern -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if (-not $package) {
        return $null
    }

    return Get-ChildItem -LiteralPath $package.FullName -Filter $RelativePattern -Recurse -ErrorAction SilentlyContinue |
        Select-Object -First 1 -ExpandProperty FullName
}

function Find-Tool {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Name,
        [Parameter(Mandatory = $true)]
        [string]$PackagePattern,
        [Parameter(Mandatory = $true)]
        [string]$RelativePattern
    )

    $command = Get-Command $Name -ErrorAction SilentlyContinue
    if ($command) {
        return $command.Source
    }

    return Find-WingetTool -PackagePattern $PackagePattern -RelativePattern $RelativePattern
}

$clangxx = Find-Tool `
    -Name "clang++.exe" `
    -PackagePattern "MartinStorsjo.LLVM-MinGW.UCRT*" `
    -RelativePattern "clang++.exe"
$cmake = Find-Tool `
    -Name "cmake.exe" `
    -PackagePattern "Kitware.CMake*" `
    -RelativePattern "cmake.exe"
$ninja = Find-Tool `
    -Name "ninja.exe" `
    -PackagePattern "Ninja-build.Ninja*" `
    -RelativePattern "ninja.exe"

if (-not $clangxx) {
    throw "clang++.exe not found. Install MartinStorsjo.LLVM-MinGW.UCRT."
}
if (-not $cmake) {
    throw "cmake.exe not found. Install Kitware.CMake."
}
if (-not $ninja) {
    throw "ninja.exe not found. Install Ninja-build.Ninja."
}

$buildDir = Join-Path $projectRoot "build/dev"
if ($Clean -and (Test-Path -LiteralPath $buildDir)) {
    $resolvedBuild = (Resolve-Path -LiteralPath $buildDir).Path
    $resolvedRoot = (Resolve-Path -LiteralPath $projectRoot).Path
    if (-not $resolvedBuild.StartsWith($resolvedRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to clean a build directory outside the project root."
    }
    Remove-Item -LiteralPath $resolvedBuild -Recurse -Force
}

$clangDir = Split-Path -Parent $clangxx
$ninjaDir = Split-Path -Parent $ninja
$env:PATH = "$clangDir;$ninjaDir;$env:PATH"

& $cmake `
    -S $projectRoot `
    -B $buildDir `
    -G Ninja `
    "-DCMAKE_BUILD_TYPE=$Configuration" `
    "-DCMAKE_CXX_COMPILER=$clangxx" `
    "-DGESTURE_ENABLE_WARNINGS_AS_ERRORS=ON"
if ($LASTEXITCODE -ne 0) {
    throw "CMake configuration failed with exit code $LASTEXITCODE."
}

& $cmake --build $buildDir
if ($LASTEXITCODE -ne 0) {
    throw "Build failed with exit code $LASTEXITCODE."
}

Push-Location $buildDir
try {
    & $cmake -E env CTEST_OUTPUT_ON_FAILURE=1 $cmake --build $buildDir --target test
    if ($LASTEXITCODE -ne 0) {
        throw "Tests failed with exit code $LASTEXITCODE."
    }
}
finally {
    Pop-Location
}

