import QtQuick
import QtQuick.Controls.Basic
import FilmDraft

// FilmDraft Pro main window. The IBM Plex fonts are registered by main.cpp (or tools/preview.py) before this loads.
ApplicationWindow {
    id: window
    width: 1440
    height: 900
    minimumWidth: 1100
    minimumHeight: 720
    visible: true
    color: Theme.pasteboard
    title: "FilmDraft Pro"


    EditWorkspace {
        id: edit
        anchors.fill: parent
    }
}
