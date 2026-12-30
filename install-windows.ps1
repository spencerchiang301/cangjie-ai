<#
.SYNOPSIS
    一鍵編譯並安裝「倉頡 AI」Windows 10/11 原生 TSF 輸入法。
.EXAMPLE
    powershell -ExecutionPolicy Bypass -File .\install-windows.ps1
.EXAMPLE
    powershell -ExecutionPolicy Bypass -File .\install-windows.ps1 -SkipBuild
#>
param(
    [string]$InstallDir = (Join-Path $env:ProgramFiles "CangJieAI"),
    [switch]$SkipBuild,
    [switch]$NoAutoStart
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoDir = $PSScriptRoot
$WinDir  = Join-Path $RepoDir "platforms\windows"
$DistDir = Join-Path $WinDir "dist"
$TipId   = "0404:{7E4A91B2-5C38-4F10-9A6D-2B8E1C4D7F01}{7E4A91B2-5C38-4F10-9A6D-2B8E1C4D7F02}"

function Test-IsAdmin {
    $identity  = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

# Build BEFORE elevating so cargo/cmake run under the user's normal PATH & toolchain.
if (-not $SkipBuild) {
    & (Join-Path $WinDir "scripts\build-windows.ps1")
}

if (-not (Test-Path (Join-Path $DistDir "x64\CangJieTSF.dll")) -or
    -not (Test-Path (Join-Path $DistDir "cangjie-daemon.exe"))) {
    throw "找不到建置產物（$DistDir）。請不要加 -SkipBuild 或先執行 platforms\windows\scripts\build-windows.ps1。"
}

# Re-launch elevated for Program Files copy, ACL, and COM/TSF registration.
if (-not (Test-IsAdmin)) {
    Write-Host "→ 需要系統管理員權限以登錄 Windows TSF 輸入法，正在請求提權..." -ForegroundColor Yellow
    $argList = @(
        "-NoProfile",
        "-ExecutionPolicy", "Bypass",
        "-File", "`"$PSCommandPath`"",
        "-InstallDir", "`"$InstallDir`"",
        "-SkipBuild"
    )
    if ($NoAutoStart) { $argList += "-NoAutoStart" }
    $proc = Start-Process -FilePath "powershell.exe" -ArgumentList $argList -Verb RunAs -PassThru -Wait
    exit $proc.ExitCode
}

Write-Host "==============================" -ForegroundColor Cyan
Write-Host " 倉頡 AI (Windows) 安裝程式" -ForegroundColor Cyan
Write-Host "==============================" -ForegroundColor Cyan
Write-Host ""

# 1. Stop running daemon
Write-Host "→ [1/5] 停止既有 cangjie-daemon..."
Get-Process -Name "cangjie-daemon" -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

# 2. Copy files safely (rename locked DLLs to .old for smooth in-place upgrade)
Write-Host "→ [2/5] 安裝檔案至 $InstallDir..."
New-Item -ItemType Directory -Path (Join-Path $InstallDir "x64") -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $InstallDir "x86") -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $InstallDir "data") -Force | Out-Null

function Install-FileSafe {
    param([string]$Source, [string]$Dest)
    if (Test-Path $Dest) {
        try {
            Copy-Item -Path $Source -Destination $Dest -Force -ErrorAction Stop
            return
        } catch {
            $oldPath = "$Dest.old.$([Guid]::NewGuid().ToString('N').Substring(0,8))"
            Move-Item -Path $Dest -Destination $oldPath -Force
            Copy-Item -Path $Source -Destination $Dest -Force
            Write-Host "   （偵測到舊版檔案使用中，已重新命名待重新登入後自動清理）" -ForegroundColor Yellow
            return
        }
    }
    Copy-Item -Path $Source -Destination $Dest -Force
}

Install-FileSafe (Join-Path $DistDir "cangjie-daemon.exe") (Join-Path $InstallDir "cangjie-daemon.exe")
Install-FileSafe (Join-Path $DistDir "data\cangjie5.txt") (Join-Path $InstallDir "data\cangjie5.txt")
Install-FileSafe (Join-Path $DistDir "data\phrases_zh_hant.txt") (Join-Path $InstallDir "data\phrases_zh_hant.txt")
Install-FileSafe (Join-Path $DistDir "x64\CangJieTSF.dll") (Join-Path $InstallDir "x64\CangJieTSF.dll")
Install-FileSafe (Join-Path $DistDir "x86\CangJieTSF.dll") (Join-Path $InstallDir "x86\CangJieTSF.dll")

# 3. Grant ALL APPLICATION PACKAGES (AppContainer) Read & Execute ACL on install directory
Write-Host "→ [3/5] 設定 AppContainer (UWP / 現代應用程式) 讀取權限..."
& icacls $InstallDir /grant "*S-1-15-2-1:(OI)(CI)RX" /T /Q | Out-Null
& icacls $InstallDir /grant "*S-1-15-2-2:(OI)(CI)RX" /T /Q 2>$null | Out-Null

# 4. Register x64 & x86 TSF COM DLLs
Write-Host "→ [4/5] 向 Windows TSF 登錄輸入法 (x64 與 x86)..."
$Dll64 = Join-Path $InstallDir "x64\CangJieTSF.dll"
$Dll86 = Join-Path $InstallDir "x86\CangJieTSF.dll"

$reg64 = Join-Path $env:SystemRoot "System32\regsvr32.exe"
$reg32 = Join-Path $env:SystemRoot "SysWOW64\regsvr32.exe"

$p64 = Start-Process -FilePath $reg64 -ArgumentList "/s", "`"$Dll64`"" -Wait -PassThru
if ($p64.ExitCode -ne 0) { throw "64-bit regsvr32 失敗 (exit $($p64.ExitCode))" }

if (Test-Path $reg32) {
    $p32 = Start-Process -FilePath $reg32 -ArgumentList "/s", "`"$Dll86`"" -Wait -PassThru
    if ($p32.ExitCode -ne 0) { throw "32-bit regsvr32 失敗 (exit $($p32.ExitCode))" }
}

# Add TIP to current user's Traditional Chinese (zh-Hant-TW) language list if available
try {
    $langList = Get-WinUserLanguageList
    $zhTw = $langList | Where-Object { $_.LanguageTag -like "zh-Hant*" -or $_.LanguageTag -eq "zh-TW" } | Select-Object -First 1
    if ($null -eq $zhTw) {
        $zhTw = New-WinUserLanguageList -Language "zh-Hant-TW" | Select-Object -First 1
        $langList.Add($zhTw)
    }
    if (-not ($zhTw.InputMethodTips -contains $TipId)) {
        $zhTw.InputMethodTips.Add($TipId)
        Set-WinUserLanguageList -LanguageList $langList -Force
    }
} catch {
    Write-Host "   （無法自動加入語言清單，請手動至 設定 → 時間與語言 → 繁體中文 → 鍵盤加入「倉頡 AI」）" -ForegroundColor Yellow
}

# 5. Prepare %LOCALAPPDATA%\cangjie-ai, register login auto-start, and start daemon
Write-Host "→ [5/5] 啟動本地引擎 cangjie-daemon.exe..."
$DataDir = Join-Path $env:LOCALAPPDATA "cangjie-ai"
New-Item -ItemType Directory -Path $DataDir -Force | Out-Null

$DaemonExe = Join-Path $InstallDir "cangjie-daemon.exe"
if (-not $NoAutoStart) {
    Set-ItemProperty -Path "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run" `
        -Name "CangJieAIDaemon" -Value "`"$DaemonExe`""
}
Start-Process -FilePath $DaemonExe -WorkingDirectory $InstallDir -WindowStyle Hidden

Write-Host ""
Write-Host "==============================" -ForegroundColor Green
Write-Host " 安裝完成！" -ForegroundColor Green
Write-Host "==============================" -ForegroundColor Green
Write-Host ""
Write-Host "使用方式："
Write-Host "  • 按 Win + Space 切換到「倉頡 AI」即可開始輸入"
Write-Host "  • 若切換清單尚未立即顯示，請登出 Windows 再重新登入一次"
Write-Host "  • 個人詞頻與詞組記憶保存於：$DataDir\memory.db"
Write-Host ""
