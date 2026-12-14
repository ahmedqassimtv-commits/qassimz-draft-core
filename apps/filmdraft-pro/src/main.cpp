// FilmDraft Pro: application entry.
// Registers the interface fonts (Barlow, Azeret Mono, Vazirmatn), sets the app icon,
// exposes the engine as "fdEngine" and loads Main.qml from the FilmDraftApp module.

#include <QDirIterator>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QtQml/QQmlExtensionPlugin>

#include "LoggingEngine.h"   // replace with your engine class

Q_IMPORT_QML_PLUGIN(FilmDraftPlugin)

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setOrganizationName(QStringLiteral("EffectDraft"));
    QGuiApplication::setApplicationName(QStringLiteral("FilmDraft Pro"));
    QGuiApplication::setApplicationVersion(QStringLiteral(FILMDRAFT_VERSION));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/assets/brand/filmdraftpro-appicon-256.png")));

    // The controls draw themselves; Basic keeps the platform style out of ScrollBars and Popups.
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QDirIterator fonts(QStringLiteral(":/fonts"), {QStringLiteral("*.ttf")});
    while (fonts.hasNext())
        QFontDatabase::addApplicationFont(fonts.next());
    // Arabic text in any Barlow field is drawn with Vazirmatn.
    QFont::insertSubstitution(QStringLiteral("Barlow"), QStringLiteral("Vazirmatn"));
    QFont uiFont(QStringLiteral("Barlow"));
    uiFont.setPixelSize(13);
    QGuiApplication::setFont(uiFont);

    LoggingEngine filmEngine;   // your engine here

    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/qt/qml"));
    engine.rootContext()->setContextProperty(QStringLiteral("fdEngine"), &filmEngine);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
                     &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);

    engine.load(QUrl(QStringLiteral("qrc:/qt/qml/FilmDraftApp/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;

    // Developer check: FILMDRAFT_SHOT=<file.png> saves the window once it has drawn, then quits (works with
    // QT_QPA_PLATFORM=offscreen, so builds can be checked without a screen).
    const QString shot = qEnvironmentVariable("FILMDRAFT_SHOT");
    if (!shot.isEmpty()) {
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        if (!window) return 2;
        QTimer::singleShot(2000, &app, [window, shot] {
            const bool ok = window->grabWindow().save(shot);
            QCoreApplication::exit(ok ? 0 : 3);
        });
    }

    return app.exec();
}
