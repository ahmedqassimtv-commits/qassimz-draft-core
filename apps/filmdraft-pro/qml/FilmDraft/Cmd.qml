pragma Singleton
import QtQuick

// One entry point from the interface to the engine.
// Every button, menu item and shortcut calls Cmd.run("<command id>", { args }).
// Main.qml sets Cmd.target to the engine object (context property "fdEngine");
// the engine implements  Q_INVOKABLE void execute(const QString &id, const QVariantMap &args).
// Without an engine the command is only logged, so the interface can be tried on its own.
// The full list of ids is in COMMANDS.md.
QtObject {
    id: cmd
    property var target: null
    property bool log: true
    signal issued(string id, var args)

    function run(id, args) {
        const a = args || {}
        if (log) console.log("[FilmDraft] " + id + (Object.keys(a).length ? " " + JSON.stringify(a) : ""))
        if (target && typeof target.execute === "function")
            target.execute(id, a)
        issued(id, a)
    }
}
