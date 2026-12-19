[Setup]
AppId={{B7C1F2D4-3A55-4E1B-9C2A-7A1D5E8F0A11}
AppName=VocalMatch VST3
AppVersion=1.0.0
AppPublisher=MixTools
DefaultDirName={commoncf64}\VST3
DisableDirPage=yes
DisableProgramGroupPage=yes
CreateAppDir=no
OutputDir=Output
OutputBaseFilename=VocalMatch_Setup
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
Uninstallable=yes

[Files]
Source: "..\build\VocalMatch_artefacts\Release\VST3\VocalMatch.vst3\*"; DestDir: "{commoncf64}\VST3\VocalMatch.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\VocalMatch.vst3"
