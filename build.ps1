param(
    [switch]$TestOnly
)

$ErrorActionPreference = "Stop"

$RepoRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
Push-Location $RepoRoot

try {
    $Compiler = "C:\GAME\mingw64\bin\g++.exe"
    if (-not (Test-Path $Compiler)) {
        $Cmd = Get-Command "g++.exe" -ErrorAction SilentlyContinue
        if ($null -eq $Cmd) {
            throw "Compiler not found at C:\GAME\mingw64\bin\g++.exe or in PATH."
        }
        $Compiler = $Cmd.Source
    }

    $BuildDir = Join-Path $RepoRoot "build"
    $DistDir = Join-Path $RepoRoot "dist"
    New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null

    $CommonFlags = @(
        "-std=c++20",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-Isrc"
    )

    $LinkFlags = @(
        "-static",
        "-static-libgcc",
        "-static-libstdc++",
        "-lole32",
        "-lshell32",
        "-luuid",
        "-ladvapi32"
    )

    $TestSources = @(Get-ChildItem -Path (Join-Path $RepoRoot "tests") -Filter "*.cpp" |
        Sort-Object Name |
        ForEach-Object { $_.FullName })

    if ($TestSources.Count -eq 0) {
        throw "No test source files found under tests\."
    }

    $CoreSources = @()
    $SrcDir = Join-Path $RepoRoot "src"
    if (Test-Path $SrcDir) {
        $CoreSources = @(Get-ChildItem -Path $SrcDir -Filter "*.cpp" |
            Where-Object { $_.Name -ne "main.cpp" } |
            Sort-Object Name |
            ForEach-Object { $_.FullName })
    }

    $TestExe = Join-Path $BuildDir "tests.exe"
    $TestCompileArgs = @() + $CommonFlags + $CoreSources + $TestSources + @("-o", $TestExe) + $LinkFlags

    Write-Host "Building test suite..."
    & $Compiler @TestCompileArgs
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }

    Write-Host "Running test suite..."
    & $TestExe
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }

    if ($TestOnly) {
        exit 0
    }

    $MainSource = Join-Path $SrcDir "main.cpp"
    if (-not (Test-Path $MainSource)) {
        Write-Host "src\main.cpp not present yet; skipping DiskSweep.exe build."
        exit 0
    }

    New-Item -ItemType Directory -Force -Path $DistDir | Out-Null
    $AppExe = Join-Path $DistDir "DiskSweep.exe"
    $AppSources = @() + $CoreSources + @($MainSource)
    $AppLinkFlags = @("-s") + $LinkFlags
    $AppCompileArgs = @() + $CommonFlags + $AppSources + @("-o", $AppExe) + $AppLinkFlags

    Write-Host "Building DiskSweep.exe..."
    & $Compiler @AppCompileArgs
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }

    $ExeInfo = Get-Item $AppExe
    $SizeMb = [math]::Round($ExeInfo.Length / 1MB, 2)
    Write-Host ("Build complete: {0} ({1:N2} MB)" -f $AppExe, $SizeMb)
    exit 0
}
finally {
    Pop-Location
}
