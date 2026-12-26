; Not Powerful Translator — Per-User Windows Installer (Inno Setup 6)
; Per-user install ({localappdata}\Programs\...) avoids unnecessary UAC prompts
; and enables smooth silent in-place upgrades (/SILENT /CLOSEAPPLICATIONS /RESTARTAPPLICATIONS).

#ifndef AppVersion
  #define AppVersion "3.3.2"
#endif
#ifndef StageDir
  #define StageDir "..\..\..\build\release-stage"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\..\dist"
#endif

[Setup]
AppId={{6F8A24A1-8C19-4E3B-9D4E-6B9F8B7D21E5}
AppName=Not Powerful Translator
AppVersion={#AppVersion}
AppVerName=Not Powerful Translator {#AppVersion}
AppPublisher=brilliantrough / pezayo
AppPublisherURL=https://github.com/brilliantrough/not-powerful-translator
AppSupportURL=https://github.com/brilliantrough/not-powerful-translator/issues
AppUpdatesURL=https://github.com/brilliantrough/not-powerful-translator/releases
DefaultDirName={autopf}\NotPowerfulTranslator
DefaultGroupName=Not Powerful Translator
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#OutputDir}
OutputBaseFilename=not-powerful-translator-v{#AppVersion}-win64-setup
SetupIconFile=..\assets\candy.ico
UninstallDisplayIcon={app}\not-powerful-translator.exe
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
CloseApplications=force
CloseApplicationsFilter=not-powerful-translator.exe
RestartApplications=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Additional shortcuts:"; Flags: unchecked

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\Not Powerful Translator"; Filename: "{app}\not-powerful-translator.exe"
Name: "{group}\Uninstall Not Powerful Translator"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Not Powerful Translator"; Filename: "{app}\not-powerful-translator.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\not-powerful-translator.exe"; Description: "Launch Not Powerful Translator"; Flags: nowait postinstall
