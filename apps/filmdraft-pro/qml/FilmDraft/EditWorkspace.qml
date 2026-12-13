import QtQuick
import QtQuick.Layouts

// The Edit workspace: header, tools, media, viewer, inspector and timeline.
// Every panel exposes its data as properties, so the engine can replace the demo arrays with real models.
Rectangle {
    id: root
    color: Theme.pasteboard

    property alias header: appHeader
    property alias tools: toolRail
    property alias media: mediaPanel
    property alias viewer: viewerPanel
    property alias inspector: inspectorPanel
    property alias timeline: timelinePanel

    ColumnLayout {
        anchors { fill: parent; margins: 4 }
        spacing: 4

        AppHeader { id: appHeader; Layout.fillWidth: true; Layout.preferredHeight: Theme.headerHeight }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: 496
            Layout.minimumHeight: 300
            spacing: 4

            ToolRail { id: toolRail; Layout.fillHeight: true; Layout.preferredWidth: 40 }
            MediaPanel {
                id: mediaPanel
                Layout.fillHeight: true
                Layout.preferredWidth: 320
                Layout.minimumWidth: 260
                clips: [
                    { name: "Felucca_Wide.mov", meta: "4K · 25 fps", duration: "01:15", label: Theme.labels.blue[0], top: "#c8571e", bottom: "#1a1430" },
                    { name: "Aswan_Drone_01.mp4", meta: "4K · 25 fps", duration: "00:42", label: Theme.labels.seafoam[0], top: "#7c9a3a", bottom: "#2a5d8a" },
                    { name: "Market_Interview_A.mov", meta: "1080p · 25 fps", duration: "06:02", label: Theme.labels.blue[0], top: "#5a3a1a", bottom: "#1c140c" },
                    { name: "Nubian_Village.mp4", meta: "4K · 25 fps", duration: "02:31", label: Theme.labels.seafoam[0], top: "#3b7fd1", bottom: "#d8a04a" },
                    { name: "Ambience_River.wav", meta: "Stereo · 48 kHz", duration: "03:00", label: Theme.labels.turquoise[0], top: "#0b97a4", bottom: "#05454c" },
                    { name: "Score_Theme_v2.wav", meta: "Stereo · 48 kHz", duration: "02:48", label: Theme.labels.fuchsia[0], top: "#ad33c0", bottom: "#4f005f" }
                ]
            }
            ViewerPanel { id: viewerPanel; Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumWidth: 420 }
            InspectorPanel { id: inspectorPanel; Layout.fillHeight: true; Layout.preferredWidth: 310; Layout.minimumWidth: 260 }
        }

        TimelinePanel {
            id: timelinePanel
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(Math.max(220, Math.min(348, root.height * 0.42)))
            Layout.minimumHeight: 220
            tracks: [
                { id: "V3", name: "Titles", height: 36, clips: [
                    { start: 0.08, length: 0.14, label: "Opening title", color: "purple", video: true, tint: "#0a0a0a" },
                    { start: 0.63, length: 0.12, label: "Lower third · Amira", color: "purple", video: true, tint: "#40007a" } ] },
                { id: "V2", name: "B-roll", height: 40, clips: [
                    { start: 0.22, length: 0.17, label: "Aswan_Drone_01", color: "seafoam", video: true, fx: true, tint: "#3c7a0f" },
                    { start: 0.52, length: 0.09, label: "Nubian_Village", color: "seafoam", video: true, tint: "#0d7dba" } ] },
                { id: "V1", name: "Main", height: 44, targeted: true, clips: [
                    { start: 0.0, length: 0.22, label: "Market_Interview_A", color: "blue", video: true, tint: "#3a280e" },
                    { start: 0.224, length: 0.25, label: "Felucca_Wide", color: "blue", video: true, fx: true, selected: true, tint: "#e06400" },
                    { start: 0.478, length: 0.30, label: "Market_Interview_A", color: "blue", video: true, tint: "#3a280e" } ] },
                { id: "A1", name: "Dialogue", height: 44, audio: true, targeted: true, clips: [
                    { start: 0.0, length: 0.22, label: "Interview A", color: "celery" },
                    { start: 0.478, length: 0.30, label: "Interview A", color: "celery" } ] },
                { id: "A2", name: "Ambience", height: 40, audio: true, clips: [
                    { start: 0.10, length: 0.58, label: "Ambience_River", color: "turquoise" } ] },
                { id: "A3", name: "Music", height: 40, audio: true, clips: [
                    { start: 0.04, length: 0.86, label: "Score_Theme_v2", color: "fuchsia" } ] }
            ]
        }
    }
}
