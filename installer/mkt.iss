; Mortal Kombat Trilogy - PC native: installer
; Build (after build.cmd): ISCC installer\mkt.iss   (output: installer\Output\MKT-PC-Native-Setup.exe)
; The player supplies their own ROM; setup has the game check it and keep it with the game's data
; (%LOCALAPPDATA%\MKTrilogyPC). No game data is in the installer.
; Silent install: MKT-PC-Native-Setup.exe /VERYSILENT /ROM="C:\path\Mortal Kombat Trilogy (USA) (Rev 2).z64"

#define AppName "Mortal Kombat Trilogy - PC native"
#define AppVersion "1.0"
#define Build "..\host\build-win"
#ifndef CRT
  #define CRT "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Redist\MSVC\14.51.36231\x64\Microsoft.VC145.CRT"
#endif

[Setup]
AppId={{6B1F3C8E-4D2A-4C1B-9A55-A55B5C000009}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=kingzmanh
DefaultDirName={autopf}\Mortal Kombat Trilogy - PC native
DefaultGroupName=Mortal Kombat Trilogy - PC native
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
OutputBaseFilename=MKT-PC-Native-Setup
SetupIconFile=..\host\res\mkt.ico
UninstallDisplayIcon={app}\MKTrilogyPC.exe
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
DisableProgramGroupPage=yes
LicenseFile=..\LICENSE

[Tasks]
Name: desktopicon; Description: "Create a desktop shortcut"; GroupDescription: "Shortcuts:"

[Files]
Source: "{#Build}\MKTrilogyPC.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Build}\SDL2.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Build}\dxcompiler.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Build}\dxil.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Build}\assets\*"; DestDir: "{app}\assets"; Flags: ignoreversion recursesubdirs
Source: "{#CRT}\msvcp140.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#CRT}\msvcp140_atomic_wait.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#CRT}\vcruntime140.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#CRT}\vcruntime140_1.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\host\launchers\Host Online.bat"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\host\launchers\Join Online.bat"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion

[Icons]
Name: "{group}\Mortal Kombat Trilogy"; Filename: "{app}\MKTrilogyPC.exe"
Name: "{group}\Mortal Kombat Trilogy - host an online game"; Filename: "{app}\MKTrilogyPC.exe"; Parameters: "--mp host"
Name: "{group}\Mortal Kombat Trilogy - join an online game"; Filename: "{app}\MKTrilogyPC.exe"; Parameters: "--mp join"
Name: "{group}\Read me"; Filename: "{app}\README.md"
Name: "{group}\Uninstall"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Mortal Kombat Trilogy"; Filename: "{app}\MKTrilogyPC.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\MKTrilogyPC.exe"; Description: "Play Mortal Kombat Trilogy now"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; what the program writes next to itself; the stored ROM, settings and saves in
; %LOCALAPPDATA%\MKTrilogyPC are the player's and stay
Type: files; Name: "{app}\crash.log"
Type: filesandordirs; Name: "{app}\mkt_data"

[Code]
var
  RomPage: TInputFileWizardPage;

function InitializeSetup: Boolean;
begin
  Result := True;
  { a silent install must be told where the ROM is, or it stops here }
  if WizardSilent and not FileExists(ExpandConstant('{param:ROM|}')) then begin
    Log('Silent install needs /ROM= pointing at the Mortal Kombat Trilogy (USA) ROM file (got [' + ExpandConstant('{param:ROM|}') + ']).');
    Result := False;
  end;
end;

procedure InitializeWizard;
begin
  RomPage := CreateInputFilePage(wpSelectDir,
    'Your game ROM',
    'The game runs from your own copy of Mortal Kombat Trilogy.',
    'Pick your Mortal Kombat Trilogy (USA) N64 ROM file (Rev 2, the "V1.2" dump). It is checked and stored with the game''s data during setup.');
  RomPage.Add('Mortal Kombat Trilogy (USA) ROM (.z64, .n64 or .v64):', 'N64 ROM (*.z64;*.n64;*.v64)|*.z64;*.n64;*.v64|All files|*.*', '.z64');
  RomPage.Values[0] := ExpandConstant('{param:ROM|}');
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if CurPageID = RomPage.ID then begin
    Log('ROM file: [' + RomPage.Values[0] + ']');
    if not FileExists(RomPage.Values[0]) then begin
      MsgBox('Please pick your Mortal Kombat Trilogy (USA) ROM file.', mbError, MB_OK);
      Result := False;
    end;
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Code: Integer;
  App: String;
begin
  if CurStep = ssPostInstall then begin
    App := ExpandConstant('{app}');
    WizardForm.StatusLabel.Caption := 'Checking your ROM...';
    if not Exec(App + '\MKTrilogyPC.exe', '--import "' + RomPage.Values[0] + '"', App, SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
      MsgBox('That file is not Mortal Kombat Trilogy (USA) Rev 2.' + #13#10 +
             'Pick the ROM in the game''s launcher when it starts.', mbError, MB_OK);
  end;
end;
