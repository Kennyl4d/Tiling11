; Tiling11 installer. Build: ISCC /DAppVersion=1.0.0 installer\Tiling11.iss
; Per-user install (no administrator prompt), so the built-in updater can run it silently.

#ifndef AppVersion
  #error AppVersion must be defined, e.g. ISCC /DAppVersion=1.0.0
#endif

#define AppName "Tiling11"
#define AppExe "Tiling11.exe"
#define AppUrl "https://github.com/Kennyl4d/Tiling11"

[Setup]
AppId={{6B1F7D2A-4C1E-4E8B-9C55-3A2E7F1D0B11}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=KENNY
AppPublisherURL={#AppUrl}
AppSupportURL={#AppUrl}/issues
AppUpdatesURL={#AppUrl}/releases
VersionInfoVersion={#AppVersion}
DefaultDirName={localappdata}\Programs\Tiling11
DisableDirPage=auto
DisableProgramGroupPage=yes
DisableReadyPage=yes
PrivilegesRequired=lowest
OutputDir=..\release
OutputBaseFilename=Tiling11-{#AppVersion}-Setup
SetupIconFile=..\assets\tiling11.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.22000
CloseApplications=no
RestartApplications=no
ShowLanguageDialog=no
LicenseFile=..\LICENSE

[Languages]
; Same languages as the application. The installer follows the Windows language.
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl"
Name: "cs"; MessagesFile: "compiler:Languages\Czech.isl"
Name: "de"; MessagesFile: "compiler:Languages\German.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
Name: "ja"; MessagesFile: "compiler:Languages\Japanese.isl"
#if FileExists(CompilerPath + "Languages\Korean.isl")
Name: "ko"; MessagesFile: "compiler:Languages\Korean.isl"
#endif
Name: "pl"; MessagesFile: "compiler:Languages\Polish.isl"
Name: "ptBR"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "tr"; MessagesFile: "compiler:Languages\Turkish.isl"
#if FileExists(CompilerPath + "Languages\ChineseSimplified.isl")
Name: "zhCN"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
#endif
#if FileExists(CompilerPath + "Languages\ChineseTraditional.isl")
Name: "zhTW"; MessagesFile: "compiler:Languages\ChineseTraditional.isl"
#endif

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[InstallDelete]
; Remove files of the previous version of the settings app before copying the new ones.
Type: filesandordirs; Name: "{app}\settings"

[Files]
Source: "..\out\Tiling11.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\out\settings\*"; DestDir: "{app}\settings"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Registry]
; The engine registers itself for autostart; remove the value on uninstall.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; ValueName: "Tiling11"; Flags: uninsdeletevalue

[Run]
; Also runs after a silent update, so Tiling11 starts again by itself.
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall

[Code]
const
  WM_CLOSE = $0010;

procedure StopTiling11;
var
  Wnd: HWND;
  I, Code: Integer;
begin
  Wnd := FindWindowByClassName('Tiling11.EngineWindow');
  if Wnd <> 0 then
  begin
    PostMessage(Wnd, WM_CLOSE, 0, 0);
    for I := 1 to 30 do
    begin
      Sleep(100);
      if FindWindowByClassName('Tiling11.EngineWindow') = 0 then
        Break;
    end;
  end;
  { Fallback for processes that did not close in time. }
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM Tiling11.exe', '', SW_HIDE, ewWaitUntilTerminated, Code);
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM Tiling11.Settings.exe', '', SW_HIDE, ewWaitUntilTerminated, Code);
  Sleep(300);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  StopTiling11;
  Result := '';
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    StopTiling11;
end;
