# Builds cangjie-daemon.exe (x64) + CangJieTSF.dll (x64 & x86) and stages into platforms/windows/dist/
param(
    [string]$Configuration = "Release",
    [switch]$SkipRust,
    [switch]$SkipIconGen
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoDir  = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
$WinDir   = Join-Path $RepoDir "platforms\windows"
$BuildDir = Join-Path $WinDir "build"
$DistDir  = Join-Path $WinDir "dist"

Write-Host "==============================" -ForegroundColor Cyan
Write-Host " 倉頡 AI (Windows) 建置腳本" -ForegroundColor Cyan
Write-Host "==============================" -ForegroundColor Cyan
Write-Host ""

# Ensure icons exist
$IconFile = Join-Path $WinDir "resources\cangjie.ico"
if (-not $SkipIconGen -and -not (Test-Path $IconFile)) {
    Write-Host "→ 產生圖示資源 (.ico)..."
    & (Join-Path $PSScriptRoot "generate_icon.ps1")
}

# 1. Build Rust daemon
$DaemonSrc = Join-Path $RepoDir "target\release\cangjie-daemon.exe"
if (-not $SkipRust) {
    if (-not (Get-Command cargo -ErrorAction SilentlyContinue)) {
        throw "找不到 Rust (cargo)。請先安裝 Rust (MSVC toolchain)：https://rustup.rs"
    }
    Write-Host "→ [1/3] 編譯 Rust daemon (cangjie-daemon.exe)..."
    Push-Location $RepoDir
    try {
        cargo build --release --bin cangjie-daemon
        if ($LASTEXITCODE -ne 0) { throw "cargo build 失敗 (exit $LASTEXITCODE)" }
    } finally {
        Pop-Location
    }
}
if (-not (Test-Path $DaemonSrc)) {
    throw "找不到編譯後的 $DaemonSrc"
}
Write-Host "   ✓ $DaemonSrc" -ForegroundColor Green

# 2. Build C++ Windows TSF COM DLL (x64 & x86)
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    throw "找不到 CMake。請安裝 CMake 及 Visual Studio Build Tools (C++ 桌面開發)。"
}

Write-Host "→ [2/3] 編譯 Windows TSF COM DLL (x64 與 x86)..."
foreach ($arch in @(
    @{ Name = "x64"; CMakeArch = "x64" },
    @{ Name = "x86"; CMakeArch = "Win32" }
)) {
    $archName = $arch.Name
    $archBuild = Join-Path $BuildDir $archName
    Write-Host "   • 建置 $archName..."
    cmake -S $WinDir -B $archBuild -A $arch.CMakeArch
    if ($LASTEXITCODE -ne 0) { throw "CMake configure ($archName) 失敗" }

    cmake --build $archBuild --config $Configuration --parallel
    if ($LASTEXITCODE -ne 0) { throw "CMake build ($archName) 失敗" }
}

# 3. Stage outputs into platforms/windows/dist/
Write-Host "→ [3/3] 整理建置產物至 $DistDir..."
if (Test-Path $DistDir) {
    Remove-Item -Path $DistDir -Recurse -Force
}
New-Item -ItemType Directory -Path (Join-Path $DistDir "x64") -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $DistDir "x86") -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $DistDir "data") -Force | Out-Null

Copy-Item $DaemonSrc (Join-Path $DistDir "cangjie-daemon.exe") -Force
Copy-Item (Join-Path $RepoDir "data\cangjie5.txt") (Join-Path $DistDir "data\cangjie5.txt") -Force
Copy-Item (Join-Path $RepoDir "data\phrases_zh_hant.txt") (Join-Path $DistDir "data\phrases_zh_hant.txt") -Force

$Dll64 = Join-Path $BuildDir "x64\$Configuration\CangJieTSF.dll"
$Dll86 = Join-Path $BuildDir "x86\$Configuration\CangJieTSF.dll"
if (-not (Test-Path $Dll64)) { throw "找不到 $Dll64" }
if (-not (Test-Path $Dll86)) { throw "找不到 $Dll86" }

Copy-Item $Dll64 (Join-Path $DistDir "x64\CangJieTSF.dll") -Force
Copy-Item $Dll86 (Join-Path $DistDir "x86\CangJieTSF.dll") -Force

Write-Host ""
Write-Host "✓ 建置完成！產物位於：$DistDir" -ForegroundColor Green
