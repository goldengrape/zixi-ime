#ifndef Stage
  #error Set /DStage to the absolute deployment staging directory
#endif
#ifndef Output
  #error Set /DOutput to the absolute output directory
#endif

[Setup]
AppId={{38B30B39-9BBC-4A7F-9324-7D35CA89DCB3}
AppName=HL-IME
AppVersion=0.1.0
AppPublisher=HL-IME
DefaultDirName={autopf}\HL-IME
DefaultGroupName=HL-IME
DisableDirPage=yes
DisableProgramGroupPage=yes
UsePreviousAppDir=no
UninstallDisplayIcon={app}\HLIME64.dll
SetupIconFile=hlime.ico
OutputDir={#Output}
OutputBaseFilename=HL-IME-0.1.0-Windows-x64-Setup
MinVersion=10.0.14393
ArchitecturesAllowed=x64compatible and not arm64
ArchitecturesInstallIn64BitMode=x64compatible and not arm64
PrivilegesRequired=admin
Compression=lzma2/fast
SolidCompression=yes
WizardStyle=modern
CloseApplications=no
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "{#Stage}\HLIME32.dll"; DestDir: "{app}"; Flags: ignoreversion restartreplace uninsrestartdelete
Source: "{#Stage}\HLIME64.dll"; DestDir: "{app}"; Flags: ignoreversion regserver 64bit restartreplace uninsrestartdelete
Source: "{#Stage}\HLIMECheck.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Stage}\HLIMECheck32.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Stage}\model\base.hlm"; DestDir: "{app}\model"; Flags: ignoreversion
Source: "{#Stage}\model\class.hlc"; DestDir: "{app}\model"; Flags: ignoreversion
Source: "{#Stage}\model\skip.hla"; DestDir: "{app}\model"; Flags: ignoreversion
Source: "{#Stage}\model\long.hlr"; DestDir: "{app}\model"; Flags: ignoreversion
Source: "{#Stage}\model\short.hlr"; DestDir: "{app}\model"; Flags: ignoreversion
Source: "{#Stage}\Zstandard-LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Stage}\Setup-guide-zh-CN.txt"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\HL-IME setup instructions"; Filename: "{app}\Setup-guide-zh-CN.txt"
