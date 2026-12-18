[Setup]
AppId=br.com.gestaoculturalpro.gcp-usb-tools
AppName=GCP-USB-TOOLS
AppPublisher=Bruno Albertini | Gestão Cultural Pro
AppVersion=1.1.0-rc.1
DefaultDirName={localappdata}\Programs\GCP-USB-TOOLS
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
OutputDir=..\dist
OutputBaseFilename=GCP-USB-TOOLS-Windows-x64-Setup
UninstallDisplayIcon={app}\gcp-usb-tools.exe
CloseApplications=yes
[Languages]
Name: "brazilianportuguese"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"
[Files]
Source: "..\build\stage\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion
[Icons]
Name: "{userprograms}\GCP-USB-TOOLS"; Filename: "{app}\gcp-usb-tools.exe"
[Run]
Filename: "{app}\gcp-usb-tools.exe"; Description: "Abrir GCP-USB-TOOLS"; Flags: postinstall nowait skipifsilent
Filename: "{app}\gcp-usb-tools.exe"; Flags: nowait skipifnotsilent; Check: IsUpdate
[Code]
function IsUpdate(): Boolean;
begin
  Result := ExpandConstant('{param:GCPUPDATE|0}') = '1';
end;
