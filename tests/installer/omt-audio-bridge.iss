; Inno Setup 6 installer. Built by CI, or by hand:
;   iscc /DAppVersion=0.1.0 tests\installer\omt-audio-bridge.iss
; Needs the package folder made by tests\scripts\build_release.ps1.
#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif
#define Pkg "..\..\out\OMT-Audio-Bridge-" + AppVersion + "-Windows-x64"

[Setup]
; Never change AppId: upgrades and uninstall depend on it.
AppId={{6B0E5B0C-6A53-4B8B-9C5E-0C9A3D4E7F21}
AppName=OMT Audio Bridge
AppVersion={#AppVersion}
AppPublisher=OMT Audio Bridge contributors
DefaultDirName={commonpf64}\OMT Audio Bridge
DisableDirPage=yes
DisableProgramGroupPage=yes
LicenseFile=..\..\LICENSE
OutputDir=..\..\out
OutputBaseFilename=OMT-Audio-Bridge-{#AppVersion}-Setup
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
Compression=lzma2
SolidCompression=yes
CloseApplications=yes

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"

[InstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\OMT Audio Bridge.vst3"

[Files]
Source: "{#Pkg}\OMT Audio Bridge.vst3\*"; DestDir: "{commoncf64}\VST3\OMT Audio Bridge.vst3"; Flags: recursesubdirs createallsubdirs ignoreversion
Source: "{#Pkg}\LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Pkg}\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
