; =====================================================================
;  Effect Draft - Windows installer (Inno Setup 6.x)
;  Build:  cmake --install build\windows-release --prefix dist
;          iscc installer\QassimzDraft.iss
;
;  Installed layout (one folder per app, Common for what every app only reads):
;
;  C:\Program Files\Effect Draft\
;    FilmDraft Pro\
;      FilmDraftPro.exe              <- the app (Qt Quick), with the Qt runtime windeployqt put beside it
;      QassimzDraftCore.dll          <- the closed-source engine (C API only)
;      avcodec-*.dll avformat-*.dll  <- FFmpeg, LGPL, dynamically linked (licences in Common\licenses)
;      qassimz-ipc-worker.exe        <- isolated decoder for untrusted files (AppContainer)
;      worker-codecs\                <- its codec DLLs, each pinned by SHA-256
;      qd-aex-host.exe               <- Adobe effect host, when the build had the After Effects SDK
;      vulkan-1.dll is NOT shipped   <- comes with the graphics driver
;    Common\
;      ui\splash, ui\tokens          <- start-up screen and design tokens
;      Panels\                       <- built-in panels
;      licenses\<component>.txt      <- every third-party licence in the build
;  %APPDATA% / %LOCALAPPDATA%\FilmDraft Pro\  <- settings, caches, plug-ins, crash reports (never Program Files)
;
;  Motion Draft Pro, Foto Draft, Sound Draft and the Draft Space hub get their folders and components here when
;  they exist: an installer that lists a missing folder does not build.
; =====================================================================

#define AppName      "Effect Draft"
#define AppVersion   "0.4.0"
#define Publisher    "Effect Draft"
#define DistDir      "..\dist"

[Setup]
AppId={{6E1C8A54-2F0B-4E37-9C7A-5A1D2C3B4E6F}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#Publisher}
DefaultDirName={autopf}\Effect Draft
DefaultGroupName=Effect Draft
DisableProgramGroupPage=yes
OutputBaseFilename=EffectDraft-Setup-{#AppVersion}
Compression=lzma2/ultra64
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
SetupIconFile=..\apps\filmdraft-pro\assets\brand\filmdraftpro.ico
UninstallDisplayIcon={app}\FilmDraft Pro\FilmDraftPro.exe
MinVersion=10.0.17763
; Code signing (owner decision: certificate and keys): SignTool=effectdraftsign $f

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "arabic";  MessagesFile: "compiler:Languages\Arabic.isl"

[Components]
Name: "filmdraft"; Description: "FilmDraft Pro - video editing (with the Draft Core engine)"; Types: full custom; Flags: fixed

[Files]
Source: "{#DistDir}\FilmDraft Pro\*"; DestDir: "{app}\FilmDraft Pro"; Components: filmdraft; Flags: ignoreversion recursesubdirs
Source: "{#DistDir}\Common\*";        DestDir: "{app}\Common";        Components: filmdraft; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{group}\FilmDraft Pro"; Filename: "{app}\FilmDraft Pro\FilmDraftPro.exe"; Components: filmdraft

[Registry]
; File association: FilmDraft Pro projects.
Root: HKCR; Subkey: ".qdmovie"; ValueType: string; ValueData: "EffectDraft.FilmDraftPro.Project"; Components: filmdraft; Flags: uninsdeletevalue
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.Project"; ValueType: string; ValueData: "FilmDraft Pro Project"; Components: filmdraft; Flags: uninsdeletekey
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.Project\DefaultIcon"; ValueType: string; ValueData: "{app}\FilmDraft Pro\FilmDraftPro.exe,0"; Components: filmdraft
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.Project\shell\open\command"; ValueType: string; ValueData: """{app}\FilmDraft Pro\FilmDraftPro.exe"" ""%1"""; Components: filmdraft
; Premiere projects: offered under "Open with" only - the user's default app is never taken over.
Root: HKCR; Subkey: ".prproj\OpenWithProgids"; ValueType: string; ValueName: "EffectDraft.FilmDraftPro.Project"; ValueData: ""; Components: filmdraft; Flags: uninsdeletevalue

[Run]
Filename: "{app}\FilmDraft Pro\FilmDraftPro.exe"; Description: "Open FilmDraft Pro"; Flags: nowait postinstall skipifsilent
