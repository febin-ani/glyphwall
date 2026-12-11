; Glyphwall installer (Inno Setup 6).
; Build:  ISCC.exe /DAppVersion=0.2.0 /DBuildDir=..\build\Release installer\glyphwall.iss
; BuildDir must hold glyphwall.exe with its shaders\ and presets\ folders, as the CMake build leaves them.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef BuildDir
  #define BuildDir "..\build\Release"
#endif

#define AppName "Glyphwall"
#define AppExe "glyphwall.exe"
#define AppUrl "https://github.com/febin-ani/glyphwall"

[Setup]
AppId={{6F2C4B1E-8A57-4E0B-9C3D-2B7A5E1F9D40}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppName}
AppPublisherURL={#AppUrl}
AppSupportURL={#AppUrl}/issues
AppUpdatesURL={#AppUrl}/releases
VersionInfoVersion={#AppVersion}
VersionInfoProductName={#AppName}
VersionInfoDescription={#AppName} Setup
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=auto
; Installs for the current user without admin rights by default; the first page offers "all users" instead.
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
LicenseFile=..\LICENSE
SetupIconFile=..\src\glyphwall.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
WizardStyle=modern
WizardSizePercent=110
WizardSmallImageFile=wizard-small-58.png,wizard-small-116.png
Compression=lzma2/max
SolidCompression=yes
OutputDir=..\dist
OutputBaseFilename=Glyphwall-Setup-{#AppVersion}
; A running Glyphwall is asked to quit just before files are copied (see [Code]).
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Shortcuts:"; Flags: unchecked
Name: "startup"; Description: "Start Glyphwall when I sign in to &Windows"; GroupDescription: "Startup:"

[Files]
Source: "{#BuildDir}\{#AppExe}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildDir}\shaders\*"; DestDir: "{app}\shaders"; Flags: ignoreversion recursesubdirs
Source: "{#BuildDir}\presets\*"; DestDir: "{app}\presets"; Flags: ignoreversion recursesubdirs
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExe}"; Comment: "Start the live wallpaper"
Name: "{group}\{#AppName} settings"; Filename: "{app}\{#AppExe}"; Parameters: "--settings"; Comment: "Change how the wallpaper looks"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Registry]
; The same value the tray's "Start with Windows" item sets, so either can turn it off.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Glyphwall"; ValueData: """{app}\{#AppExe}"""; Tasks: startup; Flags: uninsdeletevalue

[Run]
Filename: "{app}\{#AppExe}"; Description: "Start {#AppName} now"; Flags: nowait postinstall skipifsilent

[Code]
const
  WM_QUIT = $0012;

// Asks a running Glyphwall to quit (it puts the normal wallpaper back as it goes) and waits for it.
procedure CloseGlyphwall();
var
  Wnd: HWND;
  Tries: Integer;
begin
  Wnd := FindWindowByClassName('Glyphwall.Control');
  if Wnd = 0 then
    Exit;
  PostMessage(Wnd, WM_QUIT, 0, 0);
  Tries := 0;
  while (FindWindowByClassName('Glyphwall.Control') <> 0) and (Tries < 50) do
  begin
    Sleep(100);
    Tries := Tries + 1;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  CloseGlyphwall();
  Result := '';
end;

function InitializeUninstall(): Boolean;
begin
  CloseGlyphwall();
  Result := True;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  DataDir, RunValue: String;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    // The tray menu can turn startup on without the installer knowing; never leave it pointing at nothing.
    // Only remove it when it points into this installation, not at another copy of Glyphwall.
    if RegQueryStringValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Glyphwall', RunValue) and
       (Pos(Lowercase(ExpandConstant('{app}\')), Lowercase(RunValue)) > 0) then
      RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Glyphwall');
    DataDir := ExpandConstant('{userappdata}\Glyphwall');
    if DirExists(DataDir) and not UninstallSilent() then
      if MsgBox('Also delete your Glyphwall presets and settings?' + #13#10#13#10 +
                'They are in ' + DataDir + '. Choose No to keep them for a later install.',
                mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
        DelTree(DataDir, True, True, True);
  end;
end;
