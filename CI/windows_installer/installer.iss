; Windows installer for the plugin. Needs Inno Setup 6.3 or newer.
;
; Compiled by build_installer.py in this folder, which passes:
;   /DAppVersion=<version>  /DPluginName=<slug>  /DSourceDll=<path of the built dll>
;   /O<output folder>  /F<output file name without .exe>
;
; What it does:
;   * refuses to run while OBS runs (AppMutex)
;   * installs the dll to C:\ProgramData\obs-studio\plugins\<slug>\<slug>.dll (OBS 33+ layout)
;   * finds copies of the plugin under its old name and removes them
;   * tells the user when a newer full release exists on GitHub (never downloads it)
;
; The wizard has two pages: Ready (lists what is installed and removed) and
; Finished. Old copies are removed without asking; /MERGETASKS=!removeold on
; the command line keeps them. Silent installs (/SILENT, /VERYSILENT) skip
; the release check.

#ifndef AppVersion
  #error AppVersion is not defined
#endif
#ifndef PluginName
  #error PluginName is not defined
#endif
#ifndef SourceDll
  #error SourceDll is not defined
#endif

#define DisplayName "Captions plugin by Rat"
#define OldPluginName "obs_google_caption_plugin"
#define ProjectUrl "https://github.com/ratwithacompiler/OBS-captions-plugin"
#define ReleasesUrl ProjectUrl + "/releases"

[Setup]
; AppId identifies the install for upgrades and for the uninstaller. Never change it.
AppId={{1723B9C3-50E9-48A0-8476-2394D2C52006}
AppName={#DisplayName}
AppVersion={#AppVersion}
AppVerName={#DisplayName} {#AppVersion}
AppPublisher=ratwithacompiler
AppPublisherURL={#ProjectUrl}
AppSupportURL={#ProjectUrl}
AppUpdatesURL={#ReleasesUrl}
UninstallDisplayName={#DisplayName}
; OBS only looks in this one folder, so there is no directory page and an
; earlier install never changes the target.
DefaultDirName={commonappdata}\obs-studio\plugins\{#PluginName}
UsePreviousAppDir=no
DisableDirPage=yes
DirExistsWarning=no
DisableProgramGroupPage=yes
DisableWelcomePage=yes
; old copies are removed on every run, whatever an earlier run was told
UsePreviousTasks=no
; old copies sit in Program Files, which needs admin rights
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; OBS holds this mutex while it runs (portable mode uses another name and is not detected)
AppMutex=OBSStudioCore
CloseApplications=no
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Messages]
; Ready is the first page, so the stock text's "click Back to review" does not fit.
ReadyLabel2a=This plugin needs OBS Studio 33 or newer.%n%nClick Install to continue with the installation.
SetupAppRunningError=OBS Studio is currently running.%n%nPlease close it now, then click OK to continue, or Cancel to exit.
UninstallAppRunningError=OBS Studio is currently running.%n%nPlease close it now, then click OK to continue, or Cancel to exit.

; Never shown (ShouldSkipPage hides the Tasks page). It stays a task so that
; /MERGETASKS=!removeold can switch the removal off.
[Tasks]
Name: "removeold"; Description: "Remove the old version"; Check: OldCopiesFound

[Files]
Source: "{#SourceDll}"; DestDir: "{app}"; DestName: "{#PluginName}.dll"; Flags: ignoreversion

[Code]
var
  OldCopiesScanned: Boolean;
  OldFiles: TStringList;
  OldDirs: TStringList;

procedure AddUnique(List: TStringList; Value: String);
var
  I: Integer;
begin
  Value := RemoveBackslashUnlessRoot(Trim(RemoveQuotes(Trim(Value))));
  if Value = '' then
    Exit;
  for I := 0 to List.Count - 1 do
    if CompareText(List[I], Value) = 0 then
      Exit;
  List.Add(Value);
end;

// Old copies have a different file name, so OBS loads them next to the new one.
//   <OBS>\obs-plugins\64bit\<old name>.dll   where every released zip put it
//   C:\ProgramData\obs-studio\plugins\<old name>\   only if moved there by hand
// <OBS> is the default value of HKLM\SOFTWARE\OBS Studio. Both registry views
// are read because it is not known which one the OBS installer writes (the
// Steam install script writes both); the default install folders are checked as well.
procedure ScanOldCopies;
var
  Roots: TStringList;
  Path: String;
  I: Integer;
begin
  if OldCopiesScanned then
    Exit;
  OldCopiesScanned := True;
  OldFiles := TStringList.Create;
  OldDirs := TStringList.Create;

  Roots := TStringList.Create;
  try
    if IsWin64 then
    begin
      if RegQueryStringValue(HKLM64, 'SOFTWARE\OBS Studio', '', Path) then
        AddUnique(Roots, Path);
      AddUnique(Roots, ExpandConstant('{commonpf64}\obs-studio'));
    end;
    if RegQueryStringValue(HKLM32, 'SOFTWARE\OBS Studio', '', Path) then
      AddUnique(Roots, Path);
    AddUnique(Roots, ExpandConstant('{commonpf32}\obs-studio'));

    for I := 0 to Roots.Count - 1 do
    begin
      Path := Roots[I] + '\obs-plugins\64bit\{#OldPluginName}.dll';
      if FileExists(Path) then
        AddUnique(OldFiles, Path);
    end;
  finally
    Roots.Free;
  end;

  Path := ExpandConstant('{commonappdata}\obs-studio\plugins\{#OldPluginName}');
  if DirExists(Path) then
    AddUnique(OldDirs, Path);

  for I := 0 to OldFiles.Count - 1 do
    Log('old copy found: ' + OldFiles[I]);
  for I := 0 to OldDirs.Count - 1 do
    Log('old copy found: ' + OldDirs[I]);
end;

function OldCopiesFound: Boolean;
begin
  ScanOldCopies;
  Result := (OldFiles.Count > 0) or (OldDirs.Count > 0);
end;

procedure RemoveOldCopies;
var
  I: Integer;
  Failed: String;
begin
  Failed := '';
  for I := 0 to OldFiles.Count - 1 do
  begin
    if DeleteFile(OldFiles[I]) or not FileExists(OldFiles[I]) then
      Log('old copy removed: ' + OldFiles[I])
    else
      Failed := Failed + #13#10 + OldFiles[I];
  end;
  for I := 0 to OldDirs.Count - 1 do
  begin
    if DelTree(OldDirs[I], True, True, True) or not DirExists(OldDirs[I]) then
      Log('old copy removed: ' + OldDirs[I])
    else
      Failed := Failed + #13#10 + OldDirs[I];
  end;

  if Failed <> '' then
  begin
    Log('old copy NOT removed:' + Failed);
    SuppressibleMsgBox('The old version of the plugin could not be removed.' + #13#10 +
      'Please delete it by hand, otherwise OBS loads both versions:' + #13#10 + Failed,
      mbError, MB_OK, IDOK);
  end;
end;

// Setup sets up the tasks (default state plus /TASKS and /MERGETASKS) before it
// asks this, so the task works without its page.
function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := PageID = wpSelectTasks;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssInstall then
    if OldCopiesFound then
      if WizardIsTaskSelected('removeold') then
        RemoveOldCopies;
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo,
  MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
var
  I: Integer;
begin
  Result := 'Install to:' + NewLine + Space + ExpandConstant('{app}');
  if OldCopiesFound then
  begin
    Result := Result + NewLine + NewLine;
    if WizardIsTaskSelected('removeold') then
      Result := Result + 'Old version to remove:'
    else
      Result := Result + 'Old version that stays (OBS will load both versions):';
    for I := 0 to OldFiles.Count - 1 do
      Result := Result + NewLine + Space + OldFiles[I];
    for I := 0 to OldDirs.Count - 1 do
      Result := Result + NewLine + Space + OldDirs[I];
  end;
end;

// ---------------------------------------------------------------------------
// Check for a newer release
// ---------------------------------------------------------------------------

// Takes the first number off a dotted version ('0.34' -> 0, leaving '34').
// False when that part is not a plain number.
function NextVersionPart(var S: String; var Part: Integer): Boolean;
var
  P, I: Integer;
  Head: String;
begin
  Result := False;
  P := Pos('.', S);
  if P > 0 then
  begin
    Head := Copy(S, 1, P - 1);
    S := Copy(S, P + 1, Length(S));
  end
  else
  begin
    Head := S;
    S := '';
  end;
  if (Length(Head) < 1) or (Length(Head) > 9) then
    Exit;
  for I := 1 to Length(Head) do
    if (Head[I] < '0') or (Head[I] > '9') then
      Exit;
  Part := StrToInt(Head);
  Result := True;
end;

// False when the two versions cannot be compared; otherwise Newer says whether A > B.
function IsNewerVersion(A, B: String; var Newer: Boolean): Boolean;
var
  PartA, PartB: Integer;
begin
  Result := False;
  Newer := False;
  if (A = '') or (B = '') then
    Exit;
  while (A <> '') or (B <> '') do
  begin
    PartA := 0;
    PartB := 0;
    if A <> '' then
      if not NextVersionPart(A, PartA) then
        Exit;
    if B <> '' then
      if not NextVersionPart(B, PartB) then
        Exit;
    if PartA <> PartB then
    begin
      Newer := PartA > PartB;
      Result := True;
      Exit;
    end;
  end;
  Result := True;
end;

// Asks GitHub where <releases>/latest points and takes the tag from the
// redirect target (.../releases/tag/<tag>). GitHub only sends full releases
// there, never pre-releases. Redirects are followed by hand, a few at most,
// so that a renamed repository still works. Any failure just returns False.
function LatestReleaseTag(var Tag: String): Boolean;
var
  Http: Variant;
  Url, Location: String;
  Hops, P, Status: Integer;
  Done: Boolean;
begin
  Result := False;
  Tag := '';
  Url := '{#ReleasesUrl}/latest';
  Hops := 0;
  Done := False;
  try
    while not Done do
    begin
      Hops := Hops + 1;
      Http := CreateOleObject('WinHttp.WinHttpRequest.5.1');
      // resolve, connect, send, receive (milliseconds)
      Http.SetTimeouts(3000, 3000, 3000, 3000);
      Http.Open('GET', Url, False);
      // WinHttpRequestOption_EnableRedirects
      Http.Option[6] := False;
      Http.Send('');
      Status := Http.Status;
      Location := '';
      if (Status >= 300) and (Status <= 399) then
        Location := Http.GetResponseHeader('Location');
      P := Pos('/releases/tag/', Location);
      if P > 0 then
      begin
        Tag := Copy(Location, P + Length('/releases/tag/'), Length(Location));
        Done := True;
      end
      else if (Pos('https://github.com/', Location) = 1) and (Hops < 4) then
        Url := Location
      else
      begin
        Log('update check: no release found, status ' + IntToStr(Status) + ' from ' + Url);
        Done := True;
      end;
    end;
  except
    Log('update check: failed: ' + GetExceptionMessage);
  end;
  Result := Tag <> '';
end;

function HasCmdLineSwitch(Name: String): Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 1 to ParamCount do
    if CompareText(ParamStr(I), Name) = 0 then
      Result := True;
end;

// Runs before the wizard shows, so the user can stop before installing an
// outdated build. Skipped in silent installs; /UPDATECHECK forces it there,
// in which case the result only goes to the log (/LOG=<file>).
function InitializeSetup: Boolean;
var
  Tag, Latest: String;
  Newer: Boolean;
  ErrorCode: Integer;
begin
  Result := True;
  if WizardSilent and not HasCmdLineSwitch('/UPDATECHECK') then
    Exit;
  if not LatestReleaseTag(Tag) then
    Exit;

  Latest := Tag;
  if (Latest[1] = 'v') or (Latest[1] = 'V') then
    Delete(Latest, 1, 1);
  if not IsNewerVersion(Latest, '{#AppVersion}', Newer) then
  begin
    Log('update check: cannot compare release ' + Tag + ' with this installer ({#AppVersion})');
    Exit;
  end;
  if Newer then
    Log('update check: latest release ' + Tag + ' is newer than this installer ({#AppVersion})')
  else
    Log('update check: latest release ' + Tag + ' is not newer than this installer ({#AppVersion})');

  if Newer and not WizardSilent then
    if MsgBox('A newer version of {#DisplayName} is available: ' + Latest + #13#10 +
      'This installer contains version {#AppVersion}.' + #13#10#13#10 +
      'Open the download page and cancel this installation?' + #13#10 +
      'Click No to install version {#AppVersion} anyway.',
      mbConfirmation, MB_YESNO) = IDYES then
    begin
      ShellExecAsOriginalUser('open', '{#ReleasesUrl}', '', '', SW_SHOWNORMAL, ewNoWait, ErrorCode);
      Result := False;
    end;
end;
