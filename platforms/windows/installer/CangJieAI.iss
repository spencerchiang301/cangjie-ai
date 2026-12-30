; Inno Setup 6 script for 倉頡 AI (cangjie-ai) Windows 10/11 Native TSF IME
; Produces CangJieAI-Setup.exe bundling:
;   - cangjie-daemon.exe (Rust core + SQLite memory + AppContainer Named Pipe)
;   - data/cangjie5.txt & data/phrases_zh_hant.txt
;   - x64/CangJieTSF.dll & x86/CangJieTSF.dll

#ifndef AppVersion
  #define AppVersion "0.2.0"
#endif

#ifndef DistDir
  #define DistDir "..\dist"
#endif

#define AppName "倉頡 AI"
#define AppNameEn "CangJie AI"
#define AppPublisher "cangjie-ai"
#define AppURL "https://github.com/spencerchiang301/cangjie-ai"
#define TipIdEscaped "0404:{{7E4A91B2-5C38-4F10-9A6D-2B8E1C4D7F01}{{7E4A91B2-5C38-4F10-9A6D-2B8E1C4D7F02}"

[Setup]
AppId={{7E4A91B2-5C38-4F10-9A6D-2B8E1C4D7F00}
AppName={#AppName} ({#AppNameEn})
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}/issues
DefaultDirName={autopf}\CangJieAI
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
LicenseFile=..\..\..\LICENSE
OutputDir=..\dist-installer
OutputBaseFilename=CangJieAI-Setup
SetupIconFile=..\resources\cangjie.ico
UninstallDisplayIcon={app}\x64\CangJieTSF.dll,0
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
CloseApplications=no
RestartIfNeededByRun=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "{#DistDir}\cangjie-daemon.exe"; DestDir: "{app}"; Flags: ignoreversion restartreplace uninsrestartdelete
Source: "{#DistDir}\data\cangjie5.txt"; DestDir: "{app}\data"; Flags: ignoreversion
Source: "{#DistDir}\data\phrases_zh_hant.txt"; DestDir: "{app}\data"; Flags: ignoreversion
Source: "{#DistDir}\x86\CangJieTSF.dll"; DestDir: "{app}\x86"; Flags: ignoreversion regserver 32bit restartreplace uninsrestartdelete
Source: "{#DistDir}\x64\CangJieTSF.dll"; DestDir: "{app}\x64"; Flags: ignoreversion regserver 64bit restartreplace uninsrestartdelete

[Registry]
; Start cangjie-daemon.exe automatically at Windows login for every user (runs hidden, no console).
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "CangJieAIDaemon"; ValueData: """{app}\cangjie-daemon.exe"""; Flags: uninsdeletevalue

[Run]
; Grant ALL APPLICATION PACKAGES (UWP / AppContainer) Read & Execute access to the install folder
Filename: "{sys}\icacls.exe"; Parameters: """{app}"" /grant *S-1-15-2-1:(OI)(CI)RX /T /Q"; Flags: runhidden waituntilterminated
Filename: "{sys}\icacls.exe"; Parameters: """{app}"" /grant *S-1-15-2-2:(OI)(CI)RX /T /Q"; Flags: runhidden waituntilterminated
; Enable CangJie AI in the current user's Traditional Chinese (zh-Hant-TW) keyboard list
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -Command ""try {{ $l = Get-WinUserLanguageList; $tw = $l | Where-Object {{ $_.LanguageTag -like 'zh-Hant*' -or $_.LanguageTag -eq 'zh-TW' } | Select-Object -First 1; if (-not $tw) {{ $tw = (New-WinUserLanguageList -Language 'zh-Hant-TW') | Select-Object -First 1; $l.Add($tw) }; if (-not ($tw.InputMethodTips -contains '{#TipIdEscaped}')) {{ $tw.InputMethodTips.Add('{#TipIdEscaped}'); Set-WinUserLanguageList -LanguageList $l -Force } } catch {{}"""; Flags: runhidden waituntilterminated runasoriginaluser
; Start the local daemon immediately under the interactive user's session
Filename: "{app}\cangjie-daemon.exe"; WorkingDir: "{app}"; Flags: nowait runasoriginaluser skipifdoesntexist

[UninstallRun]
Filename: "{sys}\taskkill.exe"; Parameters: "/F /IM cangjie-daemon.exe"; Flags: runhidden waituntilterminated; RunOnceId: "StopCangJieDaemon"
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -Command ""try {{ $l = Get-WinUserLanguageList; $changed = $false; foreach ($x in $l) {{ if ($x.InputMethodTips -contains '{#TipIdEscaped}') {{ [void]$x.InputMethodTips.Remove('{#TipIdEscaped}'); $changed = $true } }; if ($changed) {{ Set-WinUserLanguageList -LanguageList $l -Force } } catch {{}"""; Flags: runhidden waituntilterminated; RunOnceId: "RemoveCangJieTip"

[Code]
procedure StopDaemonProcess;
var
  ResultCode: Integer;
begin
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM cangjie-daemon.exe', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Sleep(250);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  StopDaemonProcess;
  Result := '';
end;

function InitializeUninstall(): Boolean;
begin
  StopDaemonProcess;
  Result := True;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  DataDir: String;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    DataDir := ExpandConstant('{localappdata}\cangjie-ai');
    if DirExists(DataDir) and (not UninstallSilent) then
    begin
      if MsgBox('是否一併刪除個人詞頻與詞組記憶庫（' + DataDir + '\memory.db）？' + #13#10 +
                '選「否」可保留學習紀錄供日後重新安裝使用。',
                mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
      begin
        DelTree(DataDir, True, True, True);
      end;
    end;
  end;
end;
