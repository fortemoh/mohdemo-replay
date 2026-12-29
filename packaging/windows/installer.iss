; Inno Setup 6 script for MoH Demo Replay (Windows x64, per-user, no Admin required)

#ifndef MyAppVersion
  #define MyAppVersion "1.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\dist\MoH Demo Replay"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\dist"
#endif

[Setup]
AppId={{8E6B3A91-6D94-4C32-B42F-7C64E2D94D1B}
AppName=MoH Demo Replay
AppVersion={#MyAppVersion}
AppVerName=MoH Demo Replay {#MyAppVersion}
AppPublisher=MoH Demo Replay
AppPublisherURL=https://github.com/fortemoh/mohdemo-replay
AppSupportURL=https://github.com/fortemoh/mohdemo-replay/issues
DefaultDirName={autopf}\MoH Demo Replay
DefaultGroupName=MoH Demo Replay
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#OutputDir}
OutputBaseFilename=MoH-Demo-Replay-Setup-{#MyAppVersion}-windows-x64
SetupIconFile=..\..\misc\windows\mohreloaded.ico
UninstallDisplayIcon={app}\MoH Demo Replay.exe
UninstallDisplayName=MoH Demo Replay
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
LicenseFile=..\..\COPYING.txt

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Additional shortcuts:"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\MoH Demo Replay"; Filename: "{app}\MoH Demo Replay.exe"
Name: "{group}\Uninstall MoH Demo Replay"; Filename: "{uninstallexe}"
Name: "{autodesktop}\MoH Demo Replay"; Filename: "{app}\MoH Demo Replay.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\MoH Demo Replay.exe"; Description: "Launch MoH Demo Replay"; Flags: nowait postinstall skipifsilent
