import QtQuick

// Small section label in the interface font, capitals, e.g. "PLAYBACK RESOLUTION".
Text {
    property bool accent: false
    font.family: Theme.fontMono
    font.pixelSize: Theme.textXs
    font.letterSpacing: 0.6
    font.capitalization: Font.AllUppercase
    color: accent ? Theme.accentText : Theme.textSubdued
}
