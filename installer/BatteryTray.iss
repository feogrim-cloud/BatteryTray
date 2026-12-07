; Compile with Inno Setup 7. The payload is the portable release, unpacked as-is.
#ifndef PayloadDir
  #define PayloadDir "..\..\BatteryTray-1.1.1-release"
#endif

[Setup]
AppId={{DA50178E-AF93-4C29-90AD-E12EF85CF2C0}
AppName=BatteryTray
AppVersion=1.1.1
VersionInfoVersion=1.1.1.0
VersionInfoDescription=Установка BatteryTray
DefaultDirName={localappdata}\Programs\BatteryTray
PrivilegesRequired=lowest
SetupArchitecture=x64
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
DisableProgramGroupPage=yes
DisableDirPage=auto
SetupIconFile=..\res\app.ico
UninstallDisplayIcon={app}\BatteryTray.exe
Uninstallable=not PortableMode
AppMutex={code:UninstallMutex}
SetupMutex=BatteryTrayInstaller
OutputDir=..\..
OutputBaseFilename=BatteryTray-1.1.1-x64-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes

[Languages]
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"

[Files]
Source: "{#PayloadDir}\BatteryTray.exe"; DestDir: "{app}"; Flags: replacesameversion
Source: "{#PayloadDir}\headsetcontrol.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\README-RU.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\THIRD_PARTY_NOTICES.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\BatteryTray-1.1.1-source.zip"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\headsetcontrol-4.3.0.tar.gz"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\SHA256SUMS.txt"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{userprograms}\BatteryTray"; Filename: "{app}\BatteryTray.exe"; Check: not PortableMode

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "BatteryTray"; ValueData: """{app}\BatteryTray.exe"""; Flags: createvalueifdoesntexist; Check: EnableStartupOnNewInstall

[Run]
Filename: "{app}\BatteryTray.exe"; Description: "Запустить виджет на панели задач"; Flags: postinstall nowait skipifsilent; Check: not PortableMode

[Code]
const
  RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';
var
  NewInstall: Boolean;

function PortableMode(): Boolean;
begin
  Result := ExpandConstant('{param:PORTABLE|0}') = '1';
end;

function UninstallMutex(Param: String): String;
begin
  if IsUninstaller then
    Result := 'Local\BatteryTray'
  else
    Result := '';
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  NewInstall := not FileExists(ExpandConstant('{app}\BatteryTray.exe'));
  Result := '';
end;

function EnableStartupOnNewInstall(): Boolean;
begin
  Result := NewInstall and not PortableMode();
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Path: String;
begin
  if CurUninstallStep = usPostUninstall then
    if RegQueryStringValue(HKCU, RunKey, 'BatteryTray', Path) then
      if CompareText(Path, '"' + ExpandConstant('{app}\BatteryTray.exe') + '"') = 0 then
        RegDeleteValue(HKCU, RunKey, 'BatteryTray');
end;
