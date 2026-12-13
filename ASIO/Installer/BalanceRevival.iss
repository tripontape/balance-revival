#define AppName "Balance Revival"
#define AppVersion "0.1.0-alpha.4"
#define ClassId "{D4EEA091-6B46-4408-93A0-FC038515FA27}"
#define AsioKey "SOFTWARE\ASIO\Balance Revival"
#define ComKey "SOFTWARE\Classes\CLSID\" + ClassId

[Setup]
AppId={{507F0FB6-0EFE-4BC5-8DE8-18C5C382A148}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=Balance Revival contributors
AppPublisherURL=https://github.com/tripontape/balance-revival
AppSupportURL=https://github.com/tripontape/balance-revival/issues
AppUpdatesURL=https://github.com/tripontape/balance-revival/releases
DefaultDirName={autopf}\Balance Revival
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.15063
VersionInfoVersion=0.1.0.4
OutputDir=..\build
OutputBaseFilename=BalanceRevival-v{#AppVersion}-win-x64-Setup
WizardStyle=modern
Compression=lzma2
SolidCompression=yes
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"

[CustomMessages]
english.RegistrationConflict=The Balance Revival registration is already used by another driver. Setup has not changed it.
russian.RegistrationConflict=Регистрация Balance Revival уже используется другим драйвером. Установщик не изменил её.

[Files]
Source: "..\build\BalanceRevival.dll"; DestDir: "{app}\build"; Flags: ignoreversion uninsrestartdelete
Source: "..\build\SmokeHost.exe"; DestDir: "{app}\build"; Flags: ignoreversion
Source: "..\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion
Source: "..\..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Registry]
Root: HKLM64; Subkey: "SOFTWARE\Classes\CLSID\{{#ClassId}"; ValueType: string; ValueName: ""; ValueData: "{#AppName}"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKLM64; Subkey: "SOFTWARE\Classes\CLSID\{{#ClassId}\InprocServer32"; ValueType: string; ValueName: ""; ValueData: "{app}\build\BalanceRevival.dll"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKLM64; Subkey: "SOFTWARE\Classes\CLSID\{{#ClassId}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Both"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKLM64; Subkey: "{#AsioKey}"; ValueType: string; ValueName: "Description"; ValueData: "{#AppName}"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKLM64; Subkey: "{#AsioKey}"; ValueType: string; ValueName: "CLSID"; ValueData: "{{#ClassId}"; Flags: uninsdeletevalue uninsdeletekeyifempty

[Code]
function InitializeSetup(): Boolean;
var
  ExistingValue: String;
begin
  Result := False;
  if RegValueExists(HKLM64, '{#AsioKey}', 'CLSID') then
  begin
    if not RegQueryStringValue(HKLM64, '{#AsioKey}', 'CLSID', ExistingValue) or
       (CompareText(ExistingValue, '{#ClassId}') <> 0) then
    begin
      SuppressibleMsgBox(CustomMessage('RegistrationConflict'), mbError, MB_OK, IDOK);
      Exit;
    end;
  end;
  if RegValueExists(HKLM64, '{#ComKey}', '') then
  begin
    if not RegQueryStringValue(HKLM64, '{#ComKey}', '', ExistingValue) or
       (CompareText(ExistingValue, '{#AppName}') <> 0) then
    begin
      SuppressibleMsgBox(CustomMessage('RegistrationConflict'), mbError, MB_OK, IDOK);
      Exit;
    end;
  end;
  Result := True;
end;
