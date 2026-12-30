<#
.SYNOPSIS
    移除「倉頡 AI」Windows 10/11 原生輸入法。
.EXAMPLE
    powershell -ExecutionPolicy Bypass -File .\uninstall-windows.ps1
.EXAMPLE
    powershell -ExecutionPolicy Bypass -File .\uninstall-windows.ps1 -Purge
#>
param(
    [string]$InstallDir = (Join-Path $env:ProgramFiles "CangJieAI"),
    [switch]$Purge
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$TipId = "0404:{7E4A91B2-5C38-4F10-9A6D-2B8E1C4D7F01}{7E4A91B2-5C38-4F10-9A6D-2B8E1C4D7F02}"

function Test-IsAdmin {
    $identity  = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

if (-not (Test-IsAdmin)) {
    Write-Host "→ 需要系統管理員權限以解除登錄輸入法，正在請求提權..." -ForegroundColor Yellow
    $argList = @(
        "-NoProfile",
        "-ExecutionPolicy", "Bypass",
        "-File", "`"$PSCommandPath`"",
        "-InstallDir", "`"$InstallDir`""
    )
    if ($Purge) { $argList += "-Purge" }
    $proc = Start-Process -FilePath "powershell.exe" -ArgumentList $argList -Verb RunAs -PassThru -Wait
    exit $proc.ExitCode
}

Write-Host "→ 停止執行中的 cangjie-daemon..."
Get-Process -Name "cangjie-daemon" -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

# Remove startup entry
Remove-ItemProperty -Path "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run" `
    -Name "CangJieAIDaemon" -ErrorAction SilentlyContinue

# Remove TIP from user's language list
try {
    $langList = Get-WinUserLanguageList
    $changed = $false
    foreach ($lang in $langList) {
        if ($lang.InputMethodTips -contains $TipId) {
            [void]$lang.InputMethodTips.Remove($TipId)
            $changed = $true
        }
    }
    if ($changed) {
        Set-WinUserLanguageList -LanguageList $langList -Force
    }
} catch {
    # Ignore if language list API is unavailable
}

Write-Host "→ 解除登錄 Windows TSF COM DLL (x64 與 x86)..."
$Dll64 = Join-Path $InstallDir "x64\CangJieTSF.dll"
$Dll86 = Join-Path $InstallDir "x86\CangJieTSF.dll"
$reg64 = Join-Path $env:SystemRoot "System32\regsvr32.exe"
$reg32 = Join-Path $env:SystemRoot "SysWOW64\regsvr32.exe"

if (Test-Path $Dll64) {
    Start-Process -FilePath $reg64 -ArgumentList "/u", "/s", "`"$Dll64`"" -Wait | Out-Null
}
if ((Test-Path $Dll86) -and (Test-Path $reg32)) {
    Start-Process -FilePath $reg32 -ArgumentList "/u", "/s", "`"$Dll86`"" -Wait | Out-Null
}

Write-Host "→ 移除安裝目錄 $InstallDir..."
if (Test-Path $InstallDir) {
    try {
        Remove-Item -Path $InstallDir -Recurse -Force -ErrorAction Stop
    } catch {
        Write-Host "   ⚠ 部分 DLL 仍被系統程序鎖定，將於下次重新開機／重新登入後完成清除。" -ForegroundColor Yellow
        # Schedule delete on reboot for any remaining locked files
        Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class PendingDelete {
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    public static extern bool MoveFileEx(string lpExistingFileName, string lpNewFileName, int dwFlags);
}
"@
        Get-ChildItem -Path $InstallDir -Recurse -File | ForEach-Object {
            [PendingDelete]::MoveFileEx($_.FullName, $null, 4) | Out-Null
        }
        [PendingDelete]::MoveFileEx($InstallDir, $null, 4) | Out-Null
    }
}

$DataDir = Join-Path $env:LOCALAPPDATA "cangjie-ai"
if ($Purge) {
    if (Test-Path $DataDir) {
        Remove-Item -Path $DataDir -Recurse -Force
    }
    Write-Host "   ✓ 已連同個人記憶庫一併刪除" -ForegroundColor Green
} else {
    Write-Host "   ✓ 已保留個人記憶庫：$DataDir\memory.db" -ForegroundColor Green
    Write-Host "     （若也要刪除，請執行：powershell -ExecutionPolicy Bypass -File .\uninstall-windows.ps1 -Purge）"
}

Write-Host ""
Write-Host "✓ 倉頡 AI 移除完成。" -ForegroundColor Green
