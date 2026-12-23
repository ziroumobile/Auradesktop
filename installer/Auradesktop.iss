; Inno Setup script for Auradesktop. Built by tools\make-setup.ps1 (passes ExePath, IconPath, OutDir, AppVer).
; Packages ONLY Auradesktop.exe (UI is embedded in the exe). No obj, pdb, docs, tests or source.
#ifndef ExePath
  #define ExePath "..\dist\Auradesktop.exe"
#endif
#ifndef IconPath
  #define IconPath "..\packaging\icon.ico"
#endif
#ifndef OutDir
  #define OutDir "..\dist"
#endif
#ifndef AppVer
  #define AppVer "0.0.0"
#endif

[Setup]
AppId={{D5E7A3B1-4C28-4F6E-9B0A-7E12C8F5A6D3}
AppName=Auradesktop
AppVersion={#AppVer}
VersionInfoVersion={#AppVer}.0
AppPublisher=Auradesktop
PrivilegesRequired=lowest
DefaultDirName={localappdata}\Programs\Auradesktop
DefaultGroupName=Auradesktop
DisableProgramGroupPage=yes
; never inherit an install folder / group from an earlier build
UsePreviousAppDir=yes
UsePreviousGroup=no
UninstallDisplayIcon={app}\Auradesktop.exe
UninstallDisplayName=Auradesktop
SetupIconFile={#IconPath}
OutputDir={#OutDir}
OutputBaseFilename=Auradesktop-Setup-{#AppVer}
Compression=lzma2/ultra64
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
CloseApplications=yes
CloseApplicationsFilter=Auradesktop.exe
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "autostart"; Description: "Start Auradesktop when I sign in (hidden)"; GroupDescription: "Other:"; Flags: unchecked

[Files]
Source: "{#ExePath}"; DestDir: "{app}"; DestName: "Auradesktop.exe"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\Auradesktop"; Filename: "{app}\Auradesktop.exe"
Name: "{autodesktop}\Auradesktop"; Filename: "{app}\Auradesktop.exe"; Tasks: desktopicon
Name: "{userstartup}\Auradesktop"; Filename: "{app}\Auradesktop.exe"; Parameters: "--hidden"; Tasks: autostart

[Run]
Filename: "{app}\Auradesktop.exe"; Description: "{cm:LaunchProgram,Auradesktop}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: dirifempty; Name: "{app}"

[Code]
// Stop only the Auradesktop.exe that lives in the install folder (never other processes).
procedure StopInstalled();
var
  R: Integer;
  P: String;
begin
  P := ExpandConstant('{app}\Auradesktop.exe');
  if FileExists(P) then
    Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
      '-NoProfile -Command "Get-Process Auradesktop -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq ''' + P + ''' } | Stop-Process -Force"',
      '', SW_HIDE, ewWaitUntilTerminated, R);
end;

// Microsoft WebView2 Runtime (Evergreen): the app's UI needs it. Install it online when missing.
const
  WebView2Client = 'Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}';
  WebView2Url = 'https://go.microsoft.com/fwlink/p/?LinkId=2124703';

function HasWebView2Version(const RootKey: Integer; const SubKey: String): Boolean;
var
  V: String;
begin
  Result := RegQueryStringValue(RootKey, SubKey, 'pv', V) and (V <> '') and (V <> '0.0.0.0');
  if Result then Log('WebView2 Runtime version found: ' + V);
end;

function IsWebView2Installed(): Boolean;
begin
  Result := HasWebView2Version(HKLM32, 'SOFTWARE\' + WebView2Client);
  if (not Result) and IsWin64 then
    Result := HasWebView2Version(HKLM64, 'SOFTWARE\WOW6432Node\' + WebView2Client)
      or HasWebView2Version(HKLM64, 'SOFTWARE\' + WebView2Client);
  if not Result then
    Result := HasWebView2Version(HKCU, 'Software\' + WebView2Client);
end;

// A failure here never aborts the install; the message is suppressed in /SUPPRESSMSGBOXES runs.
procedure InstallWebView2();
var
  R: Integer;
  Cmd: String;
begin
  if IsWebView2Installed() then
  begin
    Log('WebView2 Runtime check: installed, bootstrapper skipped.');
    exit;
  end;
  Log('WebView2 Runtime check: missing, downloading the Evergreen Bootstrapper.');
  WizardForm.StatusLabel.Caption := 'Downloading and installing Microsoft WebView2 Runtime...';
  Cmd := '$ErrorActionPreference = ''Stop''; $ProgressPreference = ''SilentlyContinue''; ' +
    'try { [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12; ' +
    '$f = Join-Path $env:TEMP ''MicrosoftEdgeWebview2Setup.exe''; ' +
    'Invoke-WebRequest -UseBasicParsing -Uri ''' + WebView2Url + ''' -OutFile $f; ' +
    '$p = Start-Process -FilePath $f -ArgumentList ''/silent'',''/install'' -Wait -PassThru; ' +
    'exit $p.ExitCode } catch { exit 1 }';
  if Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
      '-NoProfile -NonInteractive -Command "' + Cmd + '"', '', SW_HIDE, ewWaitUntilTerminated, R) then
    Log('WebView2 bootstrapper finished, exit code ' + IntToStr(R))
  else
    Log('WebView2 bootstrapper: PowerShell could not be started, error ' + IntToStr(R));
  if not IsWebView2Installed() then
    SuppressibleMsgBox('The Microsoft WebView2 Runtime could not be installed. Auradesktop needs it to run.' + #13#10#13#10 +
      'Please install it manually from:' + #13#10 + WebView2Url, mbError, MB_OK, IDOK);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssInstall then StopInstalled();
  if CurStep = ssPostInstall then InstallWebView2();
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then StopInstalled();
end;
