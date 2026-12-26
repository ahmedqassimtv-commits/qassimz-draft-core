# Course pictures: the record

Every picture is opened by its own address in the cloud browser and looked at; texts below are in our own words.
"00" pictures (the same whole-window map with numbered labels) and covers (title art) are noted separately at the end.
Source lines are of /home/claude/next; screens of ours were rendered with qd-ui-pictures into /home/claude/look/course.
Size of work: S small, M medium, L large. "Decision" = a screen the owner approved, so ask before changing.

## Chapter 1

**1 Interface** (8 pictures + map): header, monitors, timeline, panel menu, workspace menus. Matches: 30+ controls. Differences:
- Tools column shows a shape tool, an object-mask tool and a generate tool as buttons of their own; ours hides the shapes behind the Pen button and has no object-mask tool in the strip (ui/Panels.cpp:2517). S (shape), M (object mask button that starts the mask there is).
- Two default buttons are missing from both monitors: proxy on/off, and sound off in Source; also "reveal/find this" at the far left (ui/MonitorButtons.cpp:55 defaultBar). The first two exist in the button grid. S.
- Project panel menu has Close/Save/Reveal Project, New Bin, New Bin From Selection, Rename, Delete, Automate, Find, Icon and Freeform as rows, "thumbnails show effects", Refresh Sort Order; ours has only close/dock/size rows, Thumbnails, List, Font Size, Preview Area, Hover Scrub, search bin, metadata, view presets, freeform (menus.json PANEL TAB; ui/PanelOptions.cpp:337). S.
- Built-in workspaces: 17 there; ours lists the fewer ones of engine/src/workspace/Workspace.cpp:590. Missing at least Essentials, Vertical, Text-Based Editing, Review, Metalogging, Production, All Panels, Learning. M.
- Edit Workspaces (rename, order, hide) and Import Workspace from Projects are absent; ours only deletes one of your own (ui/Frame.cpp:378). M.
- Window menu: ours has no Properties, no Audio Meters, no Learn row (draftui/menus/menus.json WINDOW), so a closed Properties panel cannot be brought back from the menu. S, important.
**2 New project** (7 + map): name, place, template, gear for settings, skip import mode; import mode with folders, check marks, tray, settings at the right. Differences:
- The template list is of whole project templates (three ready ones, add, open folder); ours is a list of sequence sizes under the same word (ui/Dialogs.cpp:681). File > Save as Template is missing too. M.
- "Skip import mode" check is missing in our dialog. S.
- Our dialog shows dead rows: Captured video and Previews with one choice each, and two boxes that are always off (Transcribe, Open in a new window) (ui/Dialogs.cpp:700-722). S. Decision.
- Import mode: a transcription section (language, speakers, which clips) and a media analysis switch; ours has one switch "Transcribe speech" that is always off (ui/Modes.cpp:349). M. Favourites, sort, filter, size slider: present in ours except as noted under 6.
**3 Project settings** (7 + map): four tabs. Ours is one short page (ui/ProjectTools.cpp:781). Differences:
- Safe areas: separate horizontal and vertical values; ours one value for both (ProjectTools.cpp:789). S.
- Colour tab: HDR graphics white (203), LUT interpolation, viewer gamma 2.4, two switches about log media and colour-aware effects; ours opens Sequence Settings, which has no colour row at all (ui/MenuRows.cpp:225). M.
- Scratch disks: six places, each with folder, Browse and free space; ours sends to the media cache preferences page (MenuRows.cpp:93). M.
- Ingest: besides Action also frame size, main place, proxy place, proxy watermark and a summary line; ours Action and Preset only (ProjectTools.cpp:798). M.
**4 New sequence** (8 + map): Differences:
- Presets in folders with a description and a full summary at the right; ours a flat list, no summary. M. Decision.
- Save Preset / Delete Preset are missing in ours. S.
- Editing mode list, codec and size of the preview files are missing; Maximum bit depth and render quality are drawn off for ever (ui/Dialogs.cpp:1011-1030). M.
- Tracks page there: names, type (standard, 5.1, adaptive, mono, submix), channel outputs, pan, record-open per track, mix type stereo/5.1/multichannel/mono; ours three counts only (Dialogs.cpp:983). M.
- Sequence Settings of an existing sequence: ours has size, rate, sample rate, scale-motion check; missing pixel shape, fields, display format, previews, colour (ui: seq-settings). M.
**5 Frame size and rate** (7 + map): Differences:
- Timebase list starts at 10, 12, 12.5, 15; ours starts at 23.976 (Dialogs.cpp:41, ProjectTools.cpp:38). S.
- Eight pixel shapes; ours only square (Dialogs.cpp:1005). M (engine works in square pixels).
- Social presets are 30 fps there, 25 in ours (Dialogs.cpp:31). S. Decision.
**6 Import, media browser** (8 + map): Differences:
- Media Browser bar: folder drop-down, back and forward, Ingest check with wrench, type filter, eye (view as), search field; list/thumbnail buttons and size slider below. Ours has only "up" and the path (ui/PanelsMore.cpp:341). M, important.
- Folders at the left form a tree that opens; ours lists drives and favourites flat (PanelsMore.cpp:300). M.
- Right-click has Open in Source Monitor; ours lacks it, and a double-click imports at once (PanelsMore.cpp:419-430). S, important.
- The time is written beside each name; ours shows the name only. S.
**7 Image sequence, layered and vector files** (8 + map): Differences:
- A vector (.ai) or PDF logo comes in as a still of 5 s; ours has no reader for it (no match in ui or engine/src/media). L.
- Interpret Footage also has pixel shape, field order, premultiplied alpha; ours has rate and Use/Ignore/Invert alpha (ui/ItemCommands.cpp:144). M.
- Modify has also Colour and Timecode; ours Interpret Footage and Audio Channels (MenuRows.cpp:90). M.
- Layered file window: thumbnails of the layers, Select All / None / Reset. To check with a file of ours.
**8 Project panel** (6 + map): Differences:
- File > New holds Sequence From Clip, Bin, Bin From Selection, Search Bin, Offline File, Adjustment Layer, Bars and Tone, Black Video, Color Matte, Transparent Video, Counting Leader. Ours has Project and Sequence only (ui/Frame.cpp:341), and the panel's own New Item button opens the import window (ui/Panels.cpp:805). L in all, M for bin/matte/black/transparent/adjustment as project items. The biggest gap of the chapter.
- Metadata Display there has a search, groups and saved sets; ours 12 columns with checks. Missing columns worth adding: video in/out/duration, audio in/out, tape/scene/shot/log note/good/description. M.
- Double border of the open cell, column text typed in place: ours to check.
- Edit menu: Select All Matching, Find Next, no such rows in ours. S.
- Thumbnail of a sequence shows its picture with a sequence badge; ours shows a plain glyph for every sequence (seen in o1/edit.png). M, very visible.
- 11 items text and "1 of 11 items selected": ours says it for media (Panels.cpp:738). Match.
**9 Views** (7 + map): Differences:
- Freeform options are a small window; ours a submenu with the same choices. No work.
- Freeform cards have a box under the picture with label colour; ours keeps the plain tile until options are set. S.
**10 Search** (8 + map): Differences:
- Search panel: filter and sort buttons beside the field, a type of result per heading (visuals, audio, text, metadata, markers) with counts, thumbnail size slider; ours three chips and a list (ui/SearchPanel.cpp). M.
- Search by what the picture shows, with an "analyse" bar: ○ known, L.
- The search reads the frame rate and other columns too ("23.976" finds clips); ours to check.
**11 Source monitor** (8 + map): Differences:
- A third drag button, sound and picture together (ui/Panels.cpp:662 has two). S.
- A small bracket mark by the zoom when the playhead stands on In or Out, and a grip of three lines in the middle of the marked range that moves both. Ours to check in o6.
- Markers menu: Add Range Marker, Add Range Marker to In and Out, Show All Marker Colors, Copy Paste Includes Sequence Markers; none in ours (menus.json MARKERS). S-M.
- Clip menu: Render and Replace, Restore Unrendered, Source Settings, Edit Offline: none in ours. Render and Replace M, important.
**12 Program monitor** (6 + map): lift, extract, zoom list, safe margins, rulers, export frame, comparison: all match (o5). Differences: export frame offers a bit depth row; DPX. S.
**13 Monitor menu** (6 + map): Differences:
- Six multi-camera rows (sound follows picture, top-down choice, preview monitor, quality, transmit, edit cameras): none in ours. M.
- Overlay presets as a submenu (Editing, V1 only, Custom): ours one custom set. S.
- Playback and paused lists switch off 1/16 when the frame is too small; ours always offers it. S.
**14 Playback resolution** (8 + map): Matches: render rows, line colours, dropped frame dot, both lists. The render window (percent, frame n of m, time left, details, cancel) to compare in chapter 2.
**15 Button editor** (5 + map): Matches; "find this in Project" button is the one missing of the 36 (ui/MonitorButtons.cpp:20). S.
**16 Comparison** (7 + map): Matches in place and order (o5/cv.png). Our reference side was black at 00:00 in the picture taken 600 ms after opening: to check that it is only not drawn yet. S.
**17 Guides** (8 + map): Differences:
- Add Guide there: place from left/right or top/bottom, unit percent or pixels, colour with a dropper, direction. Ours only direction and percent (o5/ag.png). The notes' tick is wrong. S-M.
- Manage Guides window with import and export; ours only a delete list (ui/MenuRows.cpp:120). S.
- View menu has Dynamic Audio Waveforms; none in ours. S.
**18 Snap and align** (5 + map): six align buttons in one row, place, anchor, scale, rotation, opacity each with a key diamond: to compare in chapter 6. Small: a transform-box button at the left of the monitor bar that turns the handles on (ours has the picture-overlay button there).
**19 Timeline** (6 + map): Matches: six buttons and their hints, header buttons, menu rows. Differences:
- Add Tracks: placement (after which track), kind of audio track, submix count; ours two numbers (o6/io.png). M.
- Menu rows "Add Audio Submix Track" and caption tracks exist in ours per the notes; to check together with Track Output Channel Assignments (○ known).
**20 Sync lock** (6 + map): crossed sync icon when off. Behaviour matches the notes; ours uses the film icon for sync. S: a crossed state must be seen (check).
**21 Source patching** (6 + map): a filled patch column at the left, grey when off, dragged to another track. Matches by code (header "Source Patch").
**22 Track targeting** (5 + map): Matches.
**23 Track height** (6 + map): Differences in the display menu: Show Source Clip Name and Label, Show Audio Clip Header on Small Tracks, Show Clip Markers, Show Duplicate Frame Markers, Show Sequence Label Color, Composite Preview During Trim, Manage Presets; header customising there is a drag editor, ours a checked submenu (ui/TimelineClips.cpp:163-215). S each; duplicate frame markers M.
**24 Insert and overwrite** (7 + map), **25 Lift and extract** (7 + map): Match. One real difference in both:
- The marked range counts the frame under the playhead: In 0, Out 5:00 reads 5:01 there; ours In 2:00, Out 5:00 reads 3:00 (o6/io.png). Mark Out must take the shown frame in. M (touches lift, extract, insert, export, durations), important.
- Clip menu there: Enable Enhance Speech, Modify, Replace Footage, Render and Replace. See 11.
**26 Timecode** (8 + map): five shapes, typed 1000 and +100: match. Differences:
- Timecode panel: lines have a label over a big number, Source Tracks as a source, Full Size and Compact; ours one big number and a small list, and it opens over the timeline and hides it (o6/io.png). S: open it floating.
- Metadata and timecode burn-in as an effect on a clip: check under effects (below).
**27 Workspaces** (8 + map): Alt+Shift+1..9 and 0 keys to check; Edit Workspaces absent (see 1). Metadata panel has two halves (clip and file), a search with arrows and a link mark that ties a field to the file; ours one list. M. Colour workspace puts scopes at the left; ours to compare.
**28 Shortcuts** (8 + map): Matches key by key (o6/ks.png). Differences: key labels of two commands at once as split colours; ready sets of two other editors.
**29 Preferences** (8 + map): Differences in values: auto save every 5 minutes (ours 10); preroll 3 s (ours 2); the transition lengths have a unit list (frames or seconds). Rows missing in ours: rich tool tips, workspace reset warning, project load error, "Project:" and "Bin:" in the tab, Default Audio Tracks (mono, stereo, 5.1, multichannel), pages Color, Control Surface, Plugins, AI Models. S each.

## Chapter 2 (all eleven compared with o7/ex.png and ui/Modes.cpp)

**30 Export settings** (8 + map): page order, sections, ranges, scaling, summary: match. Differences:
- File > Export has ten more rows: captions, EDL, OMF, markers, selection as project, OpenTimelineIO, ALE, AAF, Final Cut XML. Ours has "Media…" only (ui/Frame.cpp:347) although our engine already writes the timeline files (qd_sequence_export_interchange, sdk/include/qassimz/draft.h:720, called by the command line tool alone). S-M, very worth it.
- File name shows its ending (.mp4) and changes with the format; ours shows the name alone. S.
- Switches at the right of Captions, Effects and Metadata; ours only on Video and Audio. S.
- Work Area as a range; none in ours. S (or leave).
**31 Bitrate** (6 + map): match, including the maximum that shows up with two passes and "software" in the summary. Difference: none seen in code; the summary line "Hardware/Software Encoding" exists in ours.
**32 Codecs** (6 + map): match for the six ProRes kinds. Missing: a Quality slider and Field Order and Aspect rows with their ticks, Tier, Export Color Space, graphics white, light level rows. S each, only useful with HDR.
**33 Sound only** (7 + map): match. MP3 there starts at 192 kbps, AAC sound at 256; ours 320 for all (Modes.cpp:804). S. 8 and 32 bit whole samples missing. S.
**34 GIF** (8 + map): sizes and transparency match. Frame rates below 23.976 are missing in ours (2, 4, 5, 10, 12.5, 15, 20) (Modes.cpp:471). S, important for GIF. "Render Alpha Channel Only" missing. S.
**35 Transparent video** (7 + map): match by the notes; depth list there "8 bpc, 8 bpc + alpha, 16 bpc, 16 bpc + alpha".
**36 YouTube, TikTok** (8 + map): Preset manager has three tabs (all, system, own), import and export of presets, a summary at the right; compare with ours below. TikTok is missing in our destinations. Upload itself ○ known. S.
**37 Still frame** (5 + map): match; default "import" is on in ours (better); DPX and Targa and the depth row missing. S.
**38 Render line** (8 + map): match in colours. The window tells preview n of m, frame n of m, time left, start and elapsed. Deleting asks first. To check.
**39 Render, export, proxy** (6 + map): proxy window has frame size (half), preset, watermark, place; "Reconnect Full Resolution Media" and "Reveal proxy" rows.
**40 Export effects** (8 + map): Tone Mapping is the one of the nine that ours lacks (Modes.cpp:1077-1130). M. Loudness has a Tolerance row (2 LU). S. Start values there: logo 100 % at the centre, text 35 and opacity 40, timecode 40 and 40; ours other values. No work.
