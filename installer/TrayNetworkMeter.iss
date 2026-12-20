; ===========================================================================
; Tray Network Meter - Windows installer (Inno Setup 6)
; ===========================================================================
; Per-user install, no admin rights:
;   {localappdata}\Programs\TrayNetworkMeter\TrayNetworkMeter.exe
;   HKCU Run entry "TrayNetworkMeter" (optional, on by default)
;   Start Menu shortcut + optional Desktop shortcut
;   Settings > Apps entry (Inno uninstall key) + uninstaller
; User data in %LOCALAPPDATA%\TrayNetworkMeter is never touched by Setup or
; the uninstaller.
;
; Build with installer\make_installer.ps1 (passes /DMyVersion and /DMyExe).
; ===========================================================================

#ifndef MyVersion
  #define MyVersion "1.2.1"
#endif
#ifndef MyExe
  #define MyExe "..\dist\TrayNetworkMeter.exe"
#endif
#define MyAppName "Tray Network Meter"
#define MyAppPublisher "Sid"
#define MyAppURL "https://github.com/Sid954/tray-network-meter"
#define MyAppExeName "TrayNetworkMeter.exe"

[Setup]
AppId={{8E5B6C1D-2F4A-4C7B-9D3E-5A6F7B8C9D01}
AppName={#MyAppName}
AppVersion={#MyVersion}
AppVerName={#MyAppName} {#MyVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
AppCopyright=Copyright (C) 2026 {#MyAppPublisher}
VersionInfoVersion={#MyVersion}.0
VersionInfoProductVersion={#MyVersion}
VersionInfoTextVersion={#MyVersion}
VersionInfoCompany={#MyAppPublisher}
VersionInfoDescription={#MyAppName} Setup
VersionInfoProductName={#MyAppName}
VersionInfoOriginalFileName=TrayNetworkMeter-Setup-{#MyVersion}.exe
DefaultDirName={localappdata}\Programs\TrayNetworkMeter
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
DisableReadyPage=no
AllowNoIcons=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir=..\dist
OutputBaseFilename=TrayNetworkMeter-Setup-{#MyVersion}
SetupIconFile=..\docs\images\app.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
UninstallDisplayName={#MyAppName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
UsePreviousTasks=yes
CloseApplications=no
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "autostart"; Description: "Start {#MyAppName} when I sign in to Windows"; GroupDescription: "Startup and shortcuts:"
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Startup and shortcuts:"

[Files]
Source: "{#MyExe}"; DestDir: "{app}"; DestName: "{#MyAppExeName}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "TrayNetworkMeter"; ValueData: """{app}\{#MyAppExeName}"""; Flags: uninsdeletevalue; Tasks: autostart

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "Launch {#MyAppName}"; WorkingDir: "{app}"; Flags: nowait postinstall skipifsilent
; In-app updater: Setup is started with /RELAUNCH=1, so a silent update starts the new version.
Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"; Flags: nowait; Check: RelaunchAfterSilentUpdate

[Code]
const
  SYNCHRONIZE = $00100000;
  EVENT_MODIFY_STATE = $0002;
  ExitEventName = 'Local\TrayNetworkMeter-exit';
  SingleMutexName = 'Local\TrayNetworkMeter-single';

function OpenEventW(dwDesiredAccess: DWORD; bInheritHandle: BOOL; lpName: String): THandle;
  external 'OpenEventW@kernel32.dll stdcall delayload';
function OpenMutexW(dwDesiredAccess: DWORD; bInheritHandle: BOOL; lpName: String): THandle;
  external 'OpenMutexW@kernel32.dll stdcall delayload';
function SetEvent(hEvent: THandle): BOOL;
  external 'SetEvent@kernel32.dll stdcall delayload';
function CloseHandle(hObject: THandle): BOOL;
  external 'CloseHandle@kernel32.dll stdcall delayload';

function AppRunning(): Boolean;
var
  h: THandle;
begin
  h := OpenMutexW(SYNCHRONIZE, False, SingleMutexName);
  Result := h <> 0;
  if h <> 0 then
    CloseHandle(h);
end;

// Asks a running copy to quit through its own hand-off event and waits up to 10 s.
procedure AskAppToExit();
var
  h: THandle;
  i: Integer;
begin
  h := OpenEventW(EVENT_MODIFY_STATE, False, ExitEventName);
  if h <> 0 then
  begin
    SetEvent(h);
    CloseHandle(h);
  end;
  for i := 1 to 40 do
  begin
    if not AppRunning() then
      Exit;
    Sleep(250);
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  NeedsRestart := False;
  Result := '';
  if AppRunning() then
  begin
    AskAppToExit();
    if AppRunning() then
      Result := 'Tray Network Meter is still running. Right-click its taskbar widget, choose Exit, and run Setup again.';
  end;
end;

// True only for a silent install started by the in-app updater (/RELAUNCH=1).
function RelaunchAfterSilentUpdate(): Boolean;
begin
  Result := WizardSilent() and (ExpandConstant('{param:RELAUNCH|0}') = '1');
end;

function InitializeUninstall(): Boolean;
begin
  Result := True;
  if AppRunning() then
  begin
    AskAppToExit();
    if AppRunning() then
    begin
      MsgBox('Tray Network Meter is still running. Right-click its taskbar widget, choose Exit, and run the uninstaller again.',
             mbError, MB_OK);
      Result := False;
    end;
  end;
end;
