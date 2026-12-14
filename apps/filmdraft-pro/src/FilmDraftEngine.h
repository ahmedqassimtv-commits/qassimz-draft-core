// FilmDraft Pro: the one bridge between the interface and your engine.
//
// Every button, menu item, shortcut and dialog in the interface calls  Cmd.run(id, args).
// Ids that start with "ui." are handled by the interface itself (dialogs, workspaces, panels).
// Every other id reaches  execute(id, args)  on the object main.cpp exposes as "fdEngine".
// COMMANDS.md lists every id the interface sends and the args it passes.
//
// Subclass this, implement execute(), and push state back into the interface through the
// window's properties (see README, "State"), or through models you expose yourself.
#pragma once

#include <QObject>
#include <QString>
#include <QVariantMap>

class FilmDraftEngine : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~FilmDraftEngine() override = default;

    // Called by the interface for every command that is not "ui.*".
    Q_INVOKABLE virtual void execute(const QString &id, const QVariantMap &args) = 0;

signals:
    // Optional helpers your engine can emit; Main.qml does not depend on them.
    void statusMessage(const QString &text);
    void projectChanged(const QString &name);
};
