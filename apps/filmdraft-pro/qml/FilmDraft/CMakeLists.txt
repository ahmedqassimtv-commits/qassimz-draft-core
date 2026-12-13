# FilmDraft UI module (QML URI "FilmDraft"), built as a static library + plugin.
# The app links filmdraft_uiplugin and imports it with Q_IMPORT_QML_PLUGIN(FilmDraftPlugin).

set_source_files_properties(Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_library(filmdraft_ui STATIC)
qt_add_qml_module(filmdraft_ui
    URI FilmDraft
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    QML_FILES
        Theme.qml
        IconData.js
        Icon.qml
        BrandSymbol.qml
        EdButton.qml
        EdIconButton.qml
        EdSegmented.qml
        EdTabs.qml
        EdSlider.qml
        EdSwitch.qml
        EdSearchField.qml
        EdPanel.qml
        AppHeader.qml
        ToolRail.qml
        MediaTile.qml
        MediaPanel.qml
        ViewerPanel.qml
        PropertyRow.qml
        InspectorPanel.qml
        ClipItem.qml
        TrackHeader.qml
        TimelinePanel.qml
        EditWorkspace.qml
)
