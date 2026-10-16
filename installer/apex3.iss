; Apex3 Inno Setup kurulumu.
; Derlemek icin (Inno Setup 6 kurulu olmali):
;   iscc /DMyAppVersion=0.1.0 /DStageDir=..\dist\Apex3-0.1.0-win32 installer\apex3.iss
; build-installer.ps1 bunu otomatik yapar.

#ifndef MyAppVersion
#define MyAppVersion "0.1.0"
#endif
#ifndef StageDir
#define StageDir "..\dist\Apex3-0.1.0-win32"
#endif

#define MyAppName "Apex3"
#define MyAppPublisher "Apex3 Project"
#define MyAppURL "https://github.com/anomalyco/opencode"
#define MyExeName "apex3.exe"

[Setup]
AppId={{8F3C2D61-9B4E-4A7C-B5E8-2C9D41F7A0E3}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
; Katalog ikonu (Setup penceresi, programlar listesi, kaldirma).
SetupIconFile=..\Apex3_logo.ico
UninstallDisplayIcon={app}\bin\{#MyExeName}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
LicenseFile=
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
Name: "addtopath"; Description: "apex3 komutunu PATH'e ekle (tum kullan icin)"; GroupDescription: "Ek secenekler:"
Name: "desktopicon"; Description: "Masaustu kisayolu olustur"; GroupDescription: "Ek secenekler:"; Flags: unchecked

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
  { yol zaten var mi? }
  if Pos(';' + Uppercase(AppBin) + ';', ';' + Uppercase(OrigPath) + ';') > 0 then
    Result := False
  else
    Result := True;
end;
