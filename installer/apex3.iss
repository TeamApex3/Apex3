; Apex3 Inno Setup installer.
; To build (Inno Setup 6 must be installed):
;   iscc /DMyAppVersion=0.1.0 /DStageDir=..\dist\Apex3-0.1.0-win64 installer\apex3.iss
; build-installer.ps1 does this automatically.

#ifndef MyAppVersion
#define MyAppVersion "0.1.0"
#endif
#ifndef StageDir
#define StageDir "..\dist\Apex3-0.1.0-win64"
#endif

#define MyAppName "Apex3"
#define MyAppPublisher "Ibrahim Anadol / TakimCizgisi LSH"
#define MyAppURL "https://github.com/ibrahim-anadol/apex3"
#define MyExeName "apex3.exe"

[Setup]
AppId={{8F3C2D61-9B4E-4A7C-B5E8-2C9D41F7A0E3}}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
; Catalog icon (Setup window, Programs list, uninstall).
SetupIconFile=..\Apex3_logo.ico
UninstallDisplayIcon={app}\bin\{#MyExeName}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
LicenseFile=..\LICENSE
OutputDir=..\dist
OutputBaseFilename=Apex3-Setup-{#MyAppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
ArchitecturesAllowed=x86compatible
ArchitecturesInstallIn64BitMode=x64compatible
UninstallDisplayName={#MyAppName} {#MyAppVersion}

[Languages]
Name: "turkish"; MessagesFile: "compiler:Languages\Turkish.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "addtopath"; Description: "Add apex3 command to PATH (all users)"; GroupDescription: "Additional options:"
Name: "desktopicon"; Description: "Create desktop shortcut"; GroupDescription: "Additional options:"; Flags: unchecked

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\Apex3"; Filename: "{app}\bin\{#MyExeName}"; WorkingDir: "{app}\bin"
Name: "{group}\Apex3 Docs"; Filename: "{app}\docs"; IconFilename: "{app}\Apex3_logo.ico"
Name: "{group}\Uninstall {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Apex3"; Filename: "{app}\bin\{#MyExeName}"; Tasks: desktopicon

[Registry]
Root: HKLM; Subkey: "SYSTEM\CurrentControlSet\Control\Session Manager\Environment"; \
    ValueType: expandsz; ValueName: "Path"; ValueData: "{olddata};{app}\bin"; \
    Check: NeedsAddPath; Tasks: addtopath

[Code]
function NeedsAddPath(): Boolean;
var
  OrigPath: String;
  AppBin: String;
begin
  Result := False;
  AppBin := ExpandConstant('{app}\bin');
  if not RegQueryStringValue(HKLM,
    'SYSTEM\CurrentControlSet\Control\Session Manager\Environment',
    'Path', OrigPath) then
  begin
    Result := True;
    exit;
  end;
  { is the path already present? }
  if Pos(';' + Uppercase(AppBin) + ';', ';' + Uppercase(OrigPath) + ';') > 0 then
    Result := False
  else
    Result := True;
end;
