; =====================================================================
;  Qassimz Draft - Windows installer (Inno Setup 6.x)
;  Build:  iscc installer\QassimzDraft.iss   (after "cmake --install build --prefix dist")
;
;  Installed layout (mirrors how a creative suite is laid out on disk):
;
;  C:\Program Files\Qassimz\
;    Qassimz Draft\                 <- the hub (installs / updates / launches apps)
;      QassimzDraft.exe
;      ui\hub\index.html ...         <- hub UI (HTML, runs in WebView2)
;    Common\
;      QassimzDraftCore.dll          <- the closed-source engine, shared by all apps
;      ffmpeg\avcodec-61.dll ...     <- LGPL, dynamically linked (see licenses\)
;      vulkan-1.dll is NOT shipped   <- comes with the GPU driver
;      ui\splash\index.html          <- splash screen (HTML, shown by every app)
;      ui\tokens\md_tokens.json      <- design tokens (themes darkest / dark / light)
;      Panels\                       <- built-in HTML panels (UXP-style)
;      Plug-ins\                     <- effect plug-ins (C API + Node registry)
;    Effect Draft Pro\EffectDraftPro.exe
;    Motion Draft Pro\MotionDraftPro.exe
;    Foto Draft\FotoDraft.exe
;    Sound Draft\SoundDraft.exe
;  %APPDATA%\Qassimz\                 <- user workspaces, preferences, caches (never in Program Files)
; =====================================================================

#define AppName      "Qassimz Draft"
#define AppVersion   "0.2.0"
#define Publisher    "Qassimz"
#define DistDir      "..\dist"

[Setup]
AppId={{6E1C8A54-2F0B-4E37-9C7A-5A1D2C3B4E6F}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#Publisher}
DefaultDirName={autopf}\Qassimz
DefaultGroupName=Qassimz Draft
DisableProgramGroupPage=yes
OutputBaseFilename=QassimzDraft-Setup-{#AppVersion}
Compression=lzma2/ultra64
SolidCompression=yes
ArchitecturesAllowed=x64compatible arm64
ArchitecturesInstallIn64BitMode=x64compatible arm64
WizardStyle=modern
SetupIconFile=..\ui\brand\qassimz-draft.ico
UninstallDisplayIcon={app}\Qassimz Draft\QassimzDraft.exe
MinVersion=10.0.17763
; Code-sign the installer and every binary (signtool) so Windows SmartScreen trusts it:
; SignTool=qassimzsign $f

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "arabic";  MessagesFile: "compiler:Languages\Arabic.isl"

[Types]
Name: "full";   Description: "All Qassimz Draft apps"
Name: "custom"; Description: "Choose apps"; Flags: iscustom

[Components]
Name: "hub";    Description: "Qassimz Draft (app manager)"; Types: full custom; Flags: fixed
Name: "core";   Description: "Draft Core engine";           Types: full custom; Flags: fixed
Name: "effect"; Description: "Effect Draft Pro - video editing";         Types: full
Name: "motion"; Description: "Motion Draft Pro - motion graphics & VFX"; Types: full
Name: "foto";   Description: "Foto Draft - photo editing & design";      Types: full
Name: "sound";  Description: "Sound Draft - audio editing & mixing";     Types: full

[Files]
; engine + shared UI (closed binary; headers/source are never shipped)
Source: "{#DistDir}\Common\QassimzDraftCore.dll"; DestDir: "{app}\Common"; Components: core; Flags: ignoreversion
Source: "{#DistDir}\Common\ffmpeg\*";             DestDir: "{app}\Common\ffmpeg"; Components: core; Flags: ignoreversion recursesubdirs
Source: "..\ui\splash\*";                         DestDir: "{app}\Common\ui\splash"; Components: core; Flags: ignoreversion recursesubdirs
Source: "..\ui\tokens\*";                         DestDir: "{app}\Common\ui\tokens"; Components: core; Flags: ignoreversion
Source: "..\ui\panels\*";                         DestDir: "{app}\Common\Panels"; Components: core; Flags: ignoreversion recursesubdirs
Source: "{#DistDir}\licenses\*";                  DestDir: "{app}\Common\licenses"; Components: core; Flags: ignoreversion
; hub
Source: "{#DistDir}\Qassimz Draft\*";             DestDir: "{app}\Qassimz Draft"; Components: hub; Flags: ignoreversion recursesubdirs
; apps (thin shells over the engine)
Source: "{#DistDir}\Effect Draft Pro\*";          DestDir: "{app}\Effect Draft Pro"; Components: effect; Flags: ignoreversion recursesubdirs
Source: "{#DistDir}\Motion Draft Pro\*";          DestDir: "{app}\Motion Draft Pro"; Components: motion; Flags: ignoreversion recursesubdirs
Source: "{#DistDir}\Foto Draft\*";                DestDir: "{app}\Foto Draft"; Components: foto; Flags: ignoreversion recursesubdirs
Source: "{#DistDir}\Sound Draft\*";               DestDir: "{app}\Sound Draft"; Components: sound; Flags: ignoreversion recursesubdirs
; WebView2 runtime bootstrapper (needed for the HTML UI on older Windows 10)
Source: "{#DistDir}\redist\MicrosoftEdgeWebview2Setup.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall

[Icons]
Name: "{group}\Qassimz Draft";    Filename: "{app}\Qassimz Draft\QassimzDraft.exe"
Name: "{group}\Effect Draft Pro"; Filename: "{app}\Effect Draft Pro\EffectDraftPro.exe"; Components: effect
Name: "{group}\Motion Draft Pro"; Filename: "{app}\Motion Draft Pro\MotionDraftPro.exe"; Components: motion
Name: "{group}\Foto Draft";       Filename: "{app}\Foto Draft\FotoDraft.exe"; Components: foto
Name: "{group}\Sound Draft";      Filename: "{app}\Sound Draft\SoundDraft.exe"; Components: sound

[Registry]
; Engine location for every app and plug-in (apps load the DLL from here).
Root: HKLM; Subkey: "Software\Qassimz\Draft Core"; ValueType: string; ValueName: "Path"; ValueData: "{app}\Common"; Flags: uninsdeletekey
Root: HKLM; Subkey: "Software\Qassimz\Draft Core"; ValueType: string; ValueName: "Version"; ValueData: "{#AppVersion}"
; File associations - native documents
Root: HKCR; Subkey: ".qdmovie";  ValueType: string; ValueData: "Qassimz.EffectDraftPro.Project"; Components: effect; Flags: uninsdeletevalue
Root: HKCR; Subkey: "Qassimz.EffectDraftPro.Project"; ValueType: string; ValueData: "Effect Draft Pro Project"; Components: effect; Flags: uninsdeletekey
Root: HKCR; Subkey: "Qassimz.EffectDraftPro.Project\shell\open\command"; ValueType: string; ValueData: """{app}\Effect Draft Pro\EffectDraftPro.exe"" ""%1"""; Components: effect
Root: HKCR; Subkey: ".qdmotion"; ValueType: string; ValueData: "Qassimz.MotionDraftPro.Project"; Components: motion; Flags: uninsdeletevalue
Root: HKCR; Subkey: "Qassimz.MotionDraftPro.Project\shell\open\command"; ValueType: string; ValueData: """{app}\Motion Draft Pro\MotionDraftPro.exe"" ""%1"""; Components: motion
Root: HKCR; Subkey: ".qdphoto";  ValueType: string; ValueData: "Qassimz.FotoDraft.Document"; Components: foto; Flags: uninsdeletevalue
Root: HKCR; Subkey: "Qassimz.FotoDraft.Document\shell\open\command"; ValueType: string; ValueData: """{app}\Foto Draft\FotoDraft.exe"" ""%1"""; Components: foto
Root: HKCR; Subkey: ".qdsound";  ValueType: string; ValueData: "Qassimz.SoundDraft.Session"; Components: sound; Flags: uninsdeletevalue
Root: HKCR; Subkey: "Qassimz.SoundDraft.Session\shell\open\command"; ValueType: string; ValueData: """{app}\Sound Draft\SoundDraft.exe"" ""%1"""; Components: sound
; Adobe formats: offered under "Open with" only - we never take over the user's default app.
Root: HKCR; Subkey: ".psd\OpenWithProgids";    ValueType: string; ValueName: "Qassimz.FotoDraft.Document"; ValueData: ""; Components: foto; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".prproj\OpenWithProgids"; ValueType: string; ValueName: "Qassimz.EffectDraftPro.Project"; ValueData: ""; Components: effect; Flags: uninsdeletevalue

[Run]
Filename: "{tmp}\MicrosoftEdgeWebview2Setup.exe"; Parameters: "/silent /install"; StatusMsg: "Installing WebView2 runtime..."; Check: NeedsWebView2
Filename: "{app}\Qassimz Draft\QassimzDraft.exe"; Description: "Open Qassimz Draft"; Flags: nowait postinstall skipifsilent

[Code]
function NeedsWebView2(): Boolean;
var v: String;
begin
  Result := not RegQueryStringValue(HKLM, 'SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}', 'pv', v);
end;
