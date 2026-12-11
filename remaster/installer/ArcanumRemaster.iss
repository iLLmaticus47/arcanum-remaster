; Arcanum Remaster setup (Inno Setup 6).
;
; Built by Build-Installer.ps1, which passes:
;   AppVersion  e.g. 1.0.0
;   ExePath     the 32-bit release build of arcanum-ce.exe
;   RepoRoot    the repository root
;   OutDir      where the setup is written
;
; The setup installs into the player's own Arcanum folder. It carries no game
; data: the restored content is built on the player's machine from their own
; module archives (remaster\tools\modules\Build-ModulesMod.ps1).

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef RepoRoot
  #define RepoRoot "..\.."
#endif
#ifndef ExePath
  #define ExePath RepoRoot + "\out\build\local-vs2026-x86\Release\arcanum-ce.exe"
#endif
#ifndef OutDir
  #define OutDir RepoRoot + "\out\installer"
#endif

[Setup]
AppId={{B7E3F2A4-5C1D-4E8A-9F60-2A7D3C1E9B45}
AppName=Arcanum Remaster
AppVersion={#AppVersion}
AppVerName=Arcanum Remaster {#AppVersion}
AppPublisher=Arcanum Remaster
AppPublisherURL=https://github.com/iLLmaticus47/arcanum-remaster
AppSupportURL=https://github.com/iLLmaticus47/arcanum-remaster/issues
VersionInfoVersion={#AppVersion}
DefaultDirName={code:GuessGameDir}
AppendDefaultDirName=no
DirExistsWarning=no
DisableProgramGroupPage=yes
DisableWelcomePage=no
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline
LicenseFile={#RepoRoot}\LICENSE.md
OutputDir={#OutDir}
OutputBaseFilename=ArcanumRemaster-{#AppVersion}-Setup
UninstallFilesDir={app}\remaster-setup
UninstallDisplayName=Arcanum Remaster {#AppVersion}
UninstallDisplayIcon={app}\arcanum-ce.exe
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes

[Messages]
SelectDirLabel3=Setup will add Arcanum Remaster to your Arcanum folder (Steam or GOG). Your original game files are not changed.
SelectDirBrowseLabel=Pick the folder that holds arcanum1.dat and the modules folder, then click Next.

[Types]
Name: "full"; Description: "Everything (recommended)"
Name: "minimal"; Description: "The game with fixes only"
Name: "custom"; Description: "Choose the changes yourself"; Flags: iscustom

[Components]
Name: "main"; Description: "Arcanum Remaster (game, fixes, sharper picture, interface scaling, camera zoom)"; Types: full minimal custom; Flags: fixed
Name: "modules"; Description: "Restored content: the six multiplayer modules (Vormantown, Dusty Dunes, Time, Hellgate, Buried Secrets, Lost Dungeon of Souls) as side areas of the single-player game. Built from your own game files, takes a few minutes."; Types: full
Name: "rarity"; Description: "Item rarity: common, rare, epic, legendary and divine items (divine weapons and armor never break)"; Types: full
Name: "questitems"; Description: "Quest item markers in the inventory"; Types: full

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Shortcuts:"

[InstallDelete]
; A change that is not chosen (again) is taken away.
Type: files; Name: "{app}\rarity.ini"; Components: not rarity
Type: files; Name: "{app}\questitems.ini"; Components: not questitems

[Files]
Source: "{#ExePath}"; DestDir: "{app}"; Flags: ignoreversion; Components: main
Source: "{#RepoRoot}\remaster\data\rarity.ini"; DestDir: "{app}"; Flags: ignoreversion; Components: rarity
Source: "{#RepoRoot}\remaster\data\questitems.ini"; DestDir: "{app}"; Flags: ignoreversion; Components: questitems
Source: "{#RepoRoot}\README.md"; DestDir: "{app}\remaster-setup"; DestName: "README.md"; Flags: ignoreversion; Components: main
Source: "{#RepoRoot}\REMASTER.md"; DestDir: "{app}\remaster-setup"; Flags: ignoreversion; Components: main
Source: "{#RepoRoot}\LICENSE.md"; DestDir: "{app}\remaster-setup"; Flags: ignoreversion; Components: main
; The tools that build the restored content, laid out as in the repository.
Source: "{#RepoRoot}\remaster\installer\Install-Modules.ps1"; DestDir: "{app}\remaster-setup"; Flags: ignoreversion; Components: modules
Source: "{#RepoRoot}\remaster\tools\modules\*"; DestDir: "{app}\remaster-setup\remaster\tools\modules"; Flags: ignoreversion; Components: modules
Source: "{#RepoRoot}\remaster\tools\vormantown\*"; DestDir: "{app}\remaster-setup\remaster\tools\vormantown"; Flags: ignoreversion; Components: modules
Source: "{#RepoRoot}\remaster\tools\Build-HdInterface.ps1"; DestDir: "{app}\remaster-setup\remaster\tools"; Flags: ignoreversion; Components: modules
Source: "{#RepoRoot}\src\game\script.h"; DestDir: "{app}\remaster-setup\src\game"; Flags: ignoreversion; Components: modules

[Icons]
Name: "{autodesktop}\Arcanum Remaster"; Filename: "{app}\arcanum-ce.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\arcanum-ce.exe"; WorkingDir: "{app}"; Description: "Play Arcanum Remaster"; Flags: postinstall nowait skipifsilent runasoriginaluser

[UninstallDelete]
Type: files; Name: "{app}\modules\Arcanum.PATCH5"
Type: filesandordirs; Name: "{app}\vtconvert"
Type: filesandordirs; Name: "{app}\remaster-setup"

[Code]
const
  SettingsFile = 'remaster.ini';

var
  UiPage: TInputOptionWizardPage;
  OptPage: TInputOptionWizardPage;
  SettingsShown: Boolean;

{ ---- The game folder ---- }

function IsGameDir(Dir: String): Boolean;
begin
  Result := (Dir <> '') and FileExists(AddBackslash(Dir) + 'arcanum1.dat')
    and DirExists(AddBackslash(Dir) + 'modules');
end;

{ Steam keeps the game one folder deeper (...\common\Arcanum\Arcanum). }
function FixGameDir(Dir: String): String;
begin
  Result := RemoveBackslashUnlessRoot(Dir);
  if (not IsGameDir(Result)) and IsGameDir(AddBackslash(Result) + 'Arcanum') then
    Result := AddBackslash(Result) + 'Arcanum';
end;

function TryDir(Dir: String; var Found: String): Boolean;
begin
  Result := False;
  if Dir = '' then
    exit;
  Dir := FixGameDir(Dir);
  if IsGameDir(Dir) then begin
    Found := Dir;
    Result := True;
  end;
end;

function GuessGameDir(Param: String): String;
var
  Path, Name: String;
  Keys: TArrayOfString;
  I: Integer;
begin
  { Steam }
  if RegQueryStringValue(HKLM32, 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Steam App 500810', 'InstallLocation', Path) then
    if TryDir(Path, Result) then
      exit;
  if IsWin64 and RegQueryStringValue(HKLM64, 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Steam App 500810', 'InstallLocation', Path) then
    if TryDir(Path, Result) then
      exit;

  { GOG }
  if RegGetSubkeyNames(HKLM32, 'SOFTWARE\GOG.com\Games', Keys) then
    for I := 0 to GetArrayLength(Keys) - 1 do
      if RegQueryStringValue(HKLM32, 'SOFTWARE\GOG.com\Games\' + Keys[I], 'gameName', Name)
        and (Pos('ARCANUM', Uppercase(Name)) > 0)
        and RegQueryStringValue(HKLM32, 'SOFTWARE\GOG.com\Games\' + Keys[I], 'path', Path) then
        if TryDir(Path, Result) then
          exit;

  { The usual places }
  if TryDir(ExpandConstant('{commonpf32}\Steam\steamapps\common\Arcanum'), Result) then
    exit;
  if TryDir(ExpandConstant('{commonpf32}\GOG Galaxy\Games\Arcanum'), Result) then
    exit;
  if TryDir('C:\GOG Games\Arcanum', Result) then
    exit;

  Result := ExpandConstant('{commonpf32}\Steam\steamapps\common\Arcanum\Arcanum');
end;

{ ---- Restored content: the module archives it is built from ---- }

function MissingModules(Dir: String): String;
var
  Names: TArrayOfString;
  I: Integer;
begin
  SetArrayLength(Names, 6);
  Names[0] := 'Vormantown.dat';
  Names[1] := 'Dusty Dunes.dat';
  Names[2] := 'Time.dat';
  Names[3] := 'Hellgate.dat';
  Names[4] := 'BuriedSecrets.dat';
  Names[5] := 'LostDungeonofSouls.dat';
  Result := '';
  for I := 0 to GetArrayLength(Names) - 1 do
    if not FileExists(AddBackslash(Dir) + 'modules\' + Names[I]) then
      Result := Result + '    ' + Names[I] + #13#10;
end;

{ ---- Settings (remaster.ini) ---- }

{ A value from the remaster.ini already in the game folder, or Default. }
function ReadSetting(Key, Default: String): String;
var
  Lines: TArrayOfString;
  I, P: Integer;
  L: String;
begin
  Result := Default;
  if not LoadStringsFromFile(AddBackslash(WizardDirValue) + SettingsFile, Lines) then
    exit;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    L := Trim(Lines[I]);
    if (L = '') or (L[1] = ';') then
      continue;
    P := Pos('=', L);
    if (P > 0) and (CompareText(Trim(Copy(L, 1, P - 1)), Key) = 0) then
      Result := Trim(Copy(L, P + 1, Length(L)));
  end;
end;

procedure InitializeWizard;
begin
  UiPage := CreateInputOptionPage(wpSelectTasks,
    'Interface size', 'How large should the interface be on your screen?',
    'The bars, inventory, dialogue and menus are drawn at this size, independently of the world. You can change it later in remaster.ini (UiScale).',
    True, False);
  UiPage.Add('150% (recommended)');
  UiPage.Add('Fill the screen height (the original 800x600 layout, stretched)');
  UiPage.Add('Same scale as the world (small on large screens)');
  UiPage.SelectedValueIndex := 0;

  OptPage := CreateInputOptionPage(UiPage.ID,
    'Game options', 'Choose how the game looks and plays.',
    'You can change these later in remaster.ini, next to the game.',
    False, False);
  OptPage.Add('Mouse-wheel camera zoom in and out of the world');
  OptPage.Add('Larger dialogue text (1.5x)');
  OptPage.Add('Crisp pixel scaling instead of smooth (sharper, more blocky)');
  OptPage.Values[0] := True;
  OptPage.Values[1] := True;
  OptPage.Values[2] := False;
end;

procedure CurPageChanged(CurPageID: Integer);
var
  S: String;
begin
  { Start from the player's own settings when the game folder has them. }
  if (CurPageID = UiPage.ID) and not SettingsShown then begin
    SettingsShown := True;
    S := Lowercase(ReadSetting('UiScale', '1.5'));
    if S = 'auto' then
      UiPage.SelectedValueIndex := 1
    else if S = 'off' then
      UiPage.SelectedValueIndex := 2
    else
      UiPage.SelectedValueIndex := 0;
    OptPage.Values[0] := CompareText(ReadSetting('CameraZoom', 'on'), 'off') <> 0;
    OptPage.Values[1] := ReadSetting('TextScale', '1.5') <> '1';
    OptPage.Values[2] := CompareText(ReadSetting('Filter', 'smooth'), 'sharp') = 0;
  end;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Dir, Missing: String;
begin
  Result := True;
  if CurPageID = wpSelectDir then begin
    Dir := FixGameDir(WizardDirValue);
    if Dir <> WizardDirValue then
      WizardForm.DirEdit.Text := Dir;
    if not IsGameDir(Dir) then begin
      MsgBox('This is not an Arcanum folder:' + #13#10 + Dir + #13#10#13#10 +
        'Pick the folder that holds arcanum1.dat and the modules folder (in Steam: steamapps\common\Arcanum\Arcanum).',
        mbError, MB_OK);
      Result := False;
    end;
  end else if CurPageID = wpSelectComponents then begin
    if WizardIsComponentSelected('modules') then begin
      Missing := MissingModules(WizardDirValue);
      if Missing <> '' then begin
        MsgBox('The restored content is built from the module archives in your game''s modules folder, and these are missing:' + #13#10#13#10 +
          Missing + #13#10 + 'Untick "Restored content" to go on without it.',
          mbError, MB_OK);
        Result := False;
      end;
    end;
  end;
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo,
  MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := MemoDirInfo + NewLine + NewLine + MemoComponentsInfo + NewLine + NewLine;
  if MemoTasksInfo <> '' then
    Result := Result + MemoTasksInfo + NewLine + NewLine;
  Result := Result + 'Settings:' + NewLine + Space + 'Interface: ' + UiPage.CheckListBox.ItemCaption[UiPage.SelectedValueIndex];
  if OptPage.Values[0] then
    Result := Result + NewLine + Space + 'Camera zoom on'
  else
    Result := Result + NewLine + Space + 'Camera zoom off';
  if OptPage.Values[1] then
    Result := Result + NewLine + Space + 'Larger dialogue text';
  if OptPage.Values[2] then
    Result := Result + NewLine + Space + 'Crisp pixel scaling';
  if WizardIsComponentSelected('modules') then
    Result := Result + NewLine + NewLine + 'Building the restored content takes a few minutes after the files are copied.';
end;

procedure WriteSettings;
var
  Path, UiScale, Filter, TextScale, Zoom, S: String;
begin
  Path := ExpandConstant('{app}\') + SettingsFile;

  case UiPage.SelectedValueIndex of
    1: UiScale := 'auto';
    2: UiScale := 'off';
  else begin
    UiScale := ReadSetting('UiScale', '1.5');
    if (CompareText(UiScale, 'auto') = 0) or (CompareText(UiScale, 'off') = 0) then
      UiScale := '1.5';
  end;
  end;

  if OptPage.Values[0] then Zoom := 'on' else Zoom := 'off';

  if OptPage.Values[1] then begin
    TextScale := ReadSetting('TextScale', '1.5');
    if TextScale = '1' then
      TextScale := '1.5';
  end else
    TextScale := '1';

  if OptPage.Values[2] then Filter := 'sharp' else Filter := 'smooth';

  S := '; Arcanum Remaster settings' + #13#10 +
    ';' + #13#10 +
    '; UiScale: how many times the interface (bars, inventory, dialogue,' + #13#10 +
    '; menus, text) is magnified on screen, independently of the world.' + #13#10 +
    ';   1.5  = 150% (default)' + #13#10 +
    ';   auto = original 800x600 layout fills the screen height' + #13#10 +
    ';   off  = interface at the same scale as the world' + #13#10 +
    'UiScale = ' + UiScale + #13#10 +
    '' + #13#10 +
    '; Filter: how the picture is stretched to the screen.' + #13#10 +
    ';   smooth = high-quality resampling on the GPU (default)' + #13#10 +
    ';   sharp  = crisp pixel scaling' + #13#10 +
    'Filter = ' + Filter + #13#10 +
    '' + #13#10 +
    '; Sharpen: restores detail lost when the world is stretched (smooth filter' + #13#10 +
    '; only). 0 = off, 1 = strongest; 0.6 is the default.' + #13#10 +
    'Sharpen = ' + ReadSetting('Sharpen', '0.6') + #13#10 +
    '' + #13#10 +
    '; UiHD: draw the interface at twice its size internally (sharp text, and' + #13#10 +
    '; HD interface art if you built it). on / off' + #13#10 +
    'UiHD = ' + ReadSetting('UiHD', 'off') + #13#10 +
    '' + #13#10 +
    '; TextScale: how many times larger the dialogue options are drawn' + #13#10 +
    '; (1 = original size, up to 3). Default 1.5.' + #13#10 +
    'TextScale = ' + TextScale + #13#10 +
    '' + #13#10 +
    '; CameraZoom: smooth mouse-wheel camera zoom in/out over the world.' + #13#10 +
    'CameraZoom = ' + Zoom + #13#10;

  if FileExists(Path) then
    FileCopy(Path, Path + '.bak', False);
  if not SaveStringToFile(Path, S, False) then
    MsgBox('Could not write ' + Path + '. The game will make one with the default settings.', mbError, MB_OK);
end;

procedure BuildModules;
var
  Code: Integer;
  Params: String;
begin
  WizardForm.StatusLabel.Caption := 'Building the restored content from your game files (a few minutes)...';
  WizardForm.ProgressGauge.Style := npbstMarquee;
  Params := '-NoProfile -ExecutionPolicy Bypass -File "' + ExpandConstant('{app}\remaster-setup\Install-Modules.ps1') +
    '" -GameDir "' + ExpandConstant('{app}') + '"';
  if not Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'), Params,
    ExpandConstant('{app}'), SW_SHOWMINNOACTIVE, ewWaitUntilTerminated, Code) or (Code <> 0) then
    MsgBox('The restored content could not be built. The game works without it.' + #13#10#13#10 +
      'Details: ' + ExpandConstant('{app}\remaster-setup\build-modules.log'), mbError, MB_OK);
  WizardForm.ProgressGauge.Style := npbstNormal;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then begin
    WriteSettings;
    if WizardIsComponentSelected('modules') then
      BuildModules;
  end;
end;
