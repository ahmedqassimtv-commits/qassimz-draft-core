; =====================================================================
;  FilmDraft Pro 2027 - Windows installer (Inno Setup 6.x)
;  Build:  cmake --install build\windows-release --prefix dist
;          iscc installer\QassimzDraft.iss
;
;  Installed layout ({app} is the program's own folder; Common holds what every app only reads):
;
;  C:\Program Files\FilmDraft Pro 2027\
;    FilmDraftPro2027.exe            <- the app (FilmDraft Pro 2027, drawn by DraftUI)
;    EffectDraftCore.dll             <- the closed-source engine (C API only)
;    avcodec-*.dll avformat-*.dll    <- FFmpeg, LGPL, dynamically linked (licences in Common\licenses)
;    qassimz-ipc-worker.exe          <- isolated decoder for untrusted files (AppContainer)
;    worker-codecs\                  <- its codec DLLs, each pinned by SHA-256
;    qd-aex-host.exe                 <- Adobe effect host, when the build had the After Effects SDK
;    draft-gpl-encoder.exe           <- the separate GPL encoder (H.264/H.265 with a real quality setting).
;                                       It sits beside the program because that is where the engine looks for it;
;                                       the engine starts it and never links it. Absent on a release that cannot
;                                       carry it, and then the export rows say why (encoder-gpl/BUILD.md).
;    vulkan-1.dll is NOT shipped     <- comes with the graphics driver
;    Common\
;      ui\splash, ui\tokens          <- start-up screen and design tokens
;      Panels\                        <- built-in panels
;      licenses\<component>.txt       <- every third-party licence in the build
;      licenses\encoder-gpl\         <- that program's licence, build instructions, and the source of the exact
;                                       build shipped (GPL-2.0 section 3; see encoder-gpl/BUILD.md)
;  %APPDATA% / %LOCALAPPDATA%\FilmDraft Pro\  <- settings, caches, plug-ins, crash reports (never Program Files)
;
;  MotionDraft Pro, FotoDraft, AudioDraft and the EffectDraft Suite hub get their folders and components here
;  when they exist: an installer that lists a missing folder does not build.
; =====================================================================

#define AppName      "FilmDraft Pro 2027"
#define AppVersion   "27.0.1"
#define Publisher    "EffectDraft"
#define DistDir      "..\dist"

; --- the Visual C++ runtime the setup runs ---------------------------------------------------------------
; The setup installs dist\vc_redist.x64.exe on a machine that lacks the runtime, so the file has to exist before this
; script compiles. Without this block a missing file surfaces as "Error on line 69: Source file ... does not exist",
; which says where the line is and nothing about what to do. With it, the compile stops here with the fix in the text.
#if !FileExists(AddBackslash(SourcePath) + "..\dist\vc_redist.x64.exe")
  #error dist\vc_redist.x64.exe is missing and the setup installs the Visual C++ runtime from it. Fix: run  pwsh tools\release\stage-redist.ps1 -Dist dist  which downloads it from Microsoft and checks its signature; or download https://aka.ms/vs/17/release/vc_redist.x64.exe into dist\ as vc_redist.x64.exe yourself. Then compile again.
#endif

[Setup]
AppId={{6E1C8A54-2F0B-4E37-9C7A-5A1D2C3B4E6F}
AppName={#AppName}
ChangesAssociations=yes
AppVersion={#AppVersion}
AppPublisher={#Publisher}
DefaultDirName={autopf}\FilmDraft Pro 2027
DefaultGroupName=FilmDraft Pro 2027
DisableProgramGroupPage=yes
OutputBaseFilename=FilmDraftPro2027-Setup-{#AppVersion}
Compression=lzma2/ultra64
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
SetupIconFile=..\apps\filmdraft-2027\assets\filmdraftpro.ico
UninstallDisplayIcon={app}\FilmDraftPro2027.exe
MinVersion=10.0.17763
; Code signing (owner decision: certificate and keys): SignTool=effectdraftsign $f

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "arabic";  MessagesFile: "compiler:Languages\Arabic.isl"

[Components]
Name: "filmdraft"; Description: "FilmDraft Pro - video editing (with the Draft Core engine)"; Types: full custom; Flags: fixed

[Files]
; The install tree is {app} itself: the program, the engine and the libraries beside it, its fonts, boards, icons
; and file types, and Common\ with the panels, the splash and every licence.
Source: "{#DistDir}\*"; DestDir: "{app}"; Excludes: "vc_redist.x64.exe"; Components: filmdraft; Flags: ignoreversion recursesubdirs
; The Visual C++ runtime the program needs: run once by the setup when the machine lacks it, never left in {app}.
Source: "{#DistDir}\vc_redist.x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall

[Icons]
Name: "{group}\FilmDraft Pro 2027"; Filename: "{app}\FilmDraftPro2027.exe"; Components: filmdraft
Name: "{group}\Third-party licences"; Filename: "{app}\Common\licenses"; Components: filmdraft

[Registry]
; File types (boards FileIcons and FxFileIcons): each with its own icon; projects open in FilmDraft Pro 2027.
Root: HKCR; Subkey: ".fdproj"; ValueType: string; ValueData: "EffectDraft.FilmDraftPro.Project"; Components: filmdraft; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".qdmovie"; ValueType: string; ValueData: "EffectDraft.FilmDraftPro.Project"; Components: filmdraft; Flags: uninsdeletevalue
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.Project"; ValueType: string; ValueData: "FilmDraft Pro Project"; Components: filmdraft; Flags: uninsdeletekey
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.Project\DefaultIcon"; ValueType: string; ValueData: "{app}\filetypes\fdproj.ico"; Components: filmdraft
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.Project\shell\open\command"; ValueType: string; ValueData: """{app}\FilmDraftPro2027.exe"" ""%1"""; Components: filmdraft
; Keyboard shortcuts, export presets, effects packs, effect presets, colour looks, graphics templates: their icons
; and names (what opens them comes with the screens that make them).
Root: HKCR; Subkey: ".fdkeys"; ValueType: string; ValueData: "EffectDraft.FilmDraftPro.Keys"; Components: filmdraft; Flags: uninsdeletevalue
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.Keys"; ValueType: string; ValueData: "FilmDraft Pro Keyboard Shortcuts"; Components: filmdraft; Flags: uninsdeletekey
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.Keys\DefaultIcon"; ValueType: string; ValueData: "{app}\filetypes\fdkeys.ico"; Components: filmdraft
Root: HKCR; Subkey: ".fdpreset"; ValueType: string; ValueData: "EffectDraft.FilmDraftPro.ExportPreset"; Components: filmdraft; Flags: uninsdeletevalue
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.ExportPreset"; ValueType: string; ValueData: "FilmDraft Pro Export Preset"; Components: filmdraft; Flags: uninsdeletekey
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.ExportPreset\DefaultIcon"; ValueType: string; ValueData: "{app}\filetypes\fdpreset.ico"; Components: filmdraft
Root: HKCR; Subkey: ".fdfx"; ValueType: string; ValueData: "EffectDraft.FilmDraftPro.EffectsPack"; Components: filmdraft; Flags: uninsdeletevalue
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.EffectsPack"; ValueType: string; ValueData: "FilmDraft Pro Effects Pack"; Components: filmdraft; Flags: uninsdeletekey
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.EffectsPack\DefaultIcon"; ValueType: string; ValueData: "{app}\filetypes\fdfx.ico"; Components: filmdraft
Root: HKCR; Subkey: ".fdfxp"; ValueType: string; ValueData: "EffectDraft.FilmDraftPro.EffectPreset"; Components: filmdraft; Flags: uninsdeletevalue
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.EffectPreset"; ValueType: string; ValueData: "FilmDraft Pro Effect Preset"; Components: filmdraft; Flags: uninsdeletekey
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.EffectPreset\DefaultIcon"; ValueType: string; ValueData: "{app}\filetypes\fdfxp.ico"; Components: filmdraft
Root: HKCR; Subkey: ".fdlook"; ValueType: string; ValueData: "EffectDraft.FilmDraftPro.Look"; Components: filmdraft; Flags: uninsdeletevalue
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.Look"; ValueType: string; ValueData: "FilmDraft Pro Colour Look"; Components: filmdraft; Flags: uninsdeletekey
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.Look\DefaultIcon"; ValueType: string; ValueData: "{app}\filetypes\fdlook.ico"; Components: filmdraft
Root: HKCR; Subkey: ".fdgt"; ValueType: string; ValueData: "EffectDraft.FilmDraftPro.GraphicsTemplate"; Components: filmdraft; Flags: uninsdeletevalue
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.GraphicsTemplate"; ValueType: string; ValueData: "FilmDraft Pro Graphics Template"; Components: filmdraft; Flags: uninsdeletekey
Root: HKCR; Subkey: "EffectDraft.FilmDraftPro.GraphicsTemplate\DefaultIcon"; ValueType: string; ValueData: "{app}\filetypes\fdgt.ico"; Components: filmdraft
; Premiere projects: offered under "Open with" only (imported into a new project) - the user's default app is never taken over.
Root: HKCR; Subkey: ".prproj\OpenWithProgids"; ValueType: string; ValueData: ""; ValueName: "EffectDraft.FilmDraftPro.Project"; Components: filmdraft; Flags: uninsdeletevalue

[Run]
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing the Visual C++ runtime..."; Check: VCRuntimeMissing; Flags: waituntilterminated
Filename: "{app}\FilmDraftPro2027.exe"; Description: "Open FilmDraft Pro 2027"; Flags: nowait postinstall skipifsilent

[Code]
// The Visual C++ 2015-2022 x64 runtime registers itself here; 14.40 or later is what the MSVC 14.4x build needs.
function VCRuntimeMissing: Boolean;
var
  Installed, Major, Minor: Cardinal;
begin
  Result := True;
  if RegQueryDWordValue(HKLM64, 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64', 'Installed', Installed) and (Installed = 1) and
     RegQueryDWordValue(HKLM64, 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64', 'Major', Major) and
     RegQueryDWordValue(HKLM64, 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64', 'Minor', Minor) then
    Result := (Major < 14) or ((Major = 14) and (Minor < 40));
end;
