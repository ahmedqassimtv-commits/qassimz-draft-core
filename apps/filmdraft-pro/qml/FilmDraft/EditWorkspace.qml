import QtQuick
import QtQuick.Layouts

// Edit workspace: tools, media, viewer, inspector, and the timeline with Markers and Index views.
// Each panel takes its data through properties, so the engine can replace the demo arrays with real models.
Item {
    id: root
    property alias tools: toolRail
    property alias media: mediaPanel
    property alias viewer: viewerPanel
    property alias inspector: inspectorPanel
    property alias timeline: timelinePanel
    property alias markersList: markersPanel
    property alias audioMeters: audioMetersPanel
    property alias timelineIndex: indexPanel
    property bool showTools: true
    property bool showMedia: true
    property bool showInspector: true
    property bool showViewer: true
    property bool showTimeline: true

    ColumnLayout {
        anchors.fill: parent
        spacing: 4

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: 496
            Layout.minimumHeight: 300
            spacing: 4

            MediaPanel {
                id: mediaPanel
                visible: root.showMedia
                Layout.fillHeight: true
                Layout.preferredWidth: root.width > 1500 ? 440 : 330
                Layout.minimumWidth: 260
                clips: [
                    { name: "Felucca_Wide.mov", kind: "video", scene: "felucca", duration: "01:15", meta: "4K · 25 fps", label: "blue", fps: "25.00", start: "00:00:00:00", video: "3840×2160", used: 3 },
                    { name: "Aswan_Drone_01.mp4", kind: "video", scene: "drone", duration: "00:42", meta: "4K · 25 fps", label: "seafoam", fps: "25.00", start: "00:00:00:00", video: "3840×2160", used: 2 },
                    { name: "Market_Interview_A.mov", kind: "video", scene: "market", duration: "06:02", meta: "1080p · 25 fps", label: "blue", fps: "25.00", start: "10:02:14:00", video: "1920×1080", used: 4 },
                    { name: "Market_Interview_B.mov", kind: "video", scene: "market", duration: "04:57", meta: "1080p · 25 fps", label: "blue", fps: "25.00", start: "10:21:40:00", video: "1920×1080", used: 0 },
                    { name: "Nubian_Village.mp4", kind: "video", scene: "village", duration: "02:31", meta: "4K · 25 fps", label: "seafoam", fps: "25.00", start: "00:00:00:00", video: "3840×2160", used: 1 },
                    { name: "Title_Plate.png", kind: "image", scene: "title", duration: "00:05", meta: "Still · 4K", label: "purple", fps: "—", start: "—", video: "3840×2160", used: 1 },
                    { name: "Ambience_River.wav", kind: "audio", scene: "river", duration: "03:00", meta: "Stereo · 48 kHz", label: "turquoise", fps: "48000 Hz", start: "00:00:00:00", video: "—", used: 1 },
                    { name: "Score_Theme_v2.wav", kind: "audio", scene: "music", duration: "02:48", meta: "Stereo · 48 kHz", label: "fuchsia", fps: "48000 Hz", start: "00:00:00:00", video: "—", used: 1 },
                    { name: "Rough cut 3", kind: "timeline", scene: "felucca", duration: "24:10", meta: "Timeline · 4K 25", label: "yellow", fps: "25.00", start: "00:00:00:00", video: "3840×2160" },
                    { name: "Assembly", kind: "timeline", scene: "desert", duration: "41:12", meta: "Timeline · 4K 25", label: "yellow", fps: "25.00", start: "00:00:00:00", video: "3840×2160" }
                ]
            }
            ViewerPanel { id: viewerPanel; visible: root.showViewer; Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumWidth: 420 }
            InspectorPanel { id: inspectorPanel; visible: root.showInspector; Layout.fillHeight: true; Layout.preferredWidth: 310; Layout.minimumWidth: 260 }
        }

        Item {
            visible: root.showTimeline
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(Math.max(220, Math.min(360, root.height * 0.42)))
            Layout.minimumHeight: 220
            // Tools sit to the left of the timeline and Audio Meters to its right, as in Premiere's Editing workspace
            ToolRail {
                id: toolRail
                visible: root.showTools
                anchors { top: parent.top; bottom: parent.bottom; left: parent.left }
                width: visible ? 36 : 0
            }
            // (Audio Meters)
            AudioMetersPanel {
                id: audioMetersPanel
                anchors { top: parent.top; bottom: parent.bottom; right: parent.right }
                width: 58
            }
            TimelinePanel {
                id: timelinePanel
                anchors { left: toolRail.right; leftMargin: toolRail.visible ? 4 : 0; top: parent.top; bottom: parent.bottom; right: audioMetersPanel.left; rightMargin: 4 }
                tracks: [
                    { id: "V3", name: "Titles", height: 36, clips: [
                        { start: 0.08, length: 0.14, label: "Opening title", color: "purple", video: true, tint: "#0a0a0a" },
                        { start: 0.63, length: 0.12, label: "Lower third · Amira", color: "purple", video: true, tint: "#40007a" } ] },
                    { id: "V2", name: "B-roll", height: 40, clips: [
                        { start: 0.22, length: 0.17, label: "Aswan_Drone_01", color: "seafoam", video: true, fx: true, tint: "#3c7a0f" },
                        { start: 0.52, length: 0.09, label: "Nubian_Village", color: "seafoam", video: true, tint: "#0d7dba" },
                        { start: 0.70, length: 0.03, label: "Drone_Alt", color: "seafoam", video: true, enabled: false, tint: "#3c7a0f" } ] },
                    { id: "V1", name: "Main", height: 44, targeted: true, patch: "V1", clips: [
                        { start: 0.0, length: 0.22, label: "Market_Interview_A", color: "blue", video: true, tint: "#3a280e" },
                        { start: 0.224, length: 0.25, label: "Felucca_Wide", color: "blue", video: true, fx: true, selected: true, tint: "#e06400" },
                        { start: 0.478, length: 0.30, label: "Market_Interview_A", color: "blue", video: true, tint: "#3a280e" } ] },
                    { id: "A1", name: "Dialogue", height: 44, audio: true, targeted: true, patch: "A1", clips: [
                        { start: 0.0, length: 0.22, label: "Interview A", color: "celery" },
                        { start: 0.478, length: 0.30, label: "Interview A", color: "celery" } ] },
                    { id: "A2", name: "Ambience", height: 40, audio: true, clips: [
                        { start: 0.10, length: 0.58, label: "Ambience_River", color: "turquoise" } ] },
                    { id: "A3", name: "Music", height: 40, audio: true, clips: [
                        { start: 0.04, length: 0.86, label: "Score_Theme_v2", color: "fuchsia" } ] }
                ]
            }
            // Markers and Index replace the tracks; the timeline header with its switch stays on top
            MarkersPanel {
                id: markersPanel
                visible: timelinePanel.bottomTab === 1
                anchors { fill: timelinePanel; topMargin: timelinePanel.headerHeight }
                radius: 0
            }
            TimelineIndexPanel {
                id: indexPanel
                visible: timelinePanel.bottomTab === 2
                anchors { fill: timelinePanel; topMargin: timelinePanel.headerHeight }
                radius: 0
            }
        }
    }
}
