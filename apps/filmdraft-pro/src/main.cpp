// FilmDraft Pro: application entry.
// Registers the IBM Plex fonts, sets the app icon and loads Main.qml from the FilmDraftApp module.
// The engine hooks in through the properties and signals of the panels in EditWorkspace (see README).

#include <QDirIterator>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QtQml/QQmlExtensionPlugin>

Q_IMPORT_QML_PLUGIN(FilmDraftPlugin)

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setOrganizationName(QStringLiteral("EffectDraft"));
    QGuiApplication::setApplicationName(QStringLiteral("FilmDraft Pro"));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/assets/brand/filmdraftpro-appicon-256.png")));

    // Our controls draw themselves; Basic keeps the platform style from leaking into ScrollBars etc.
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QDirIterator fonts(QStringLiteral(":/fonts"), {QStringLiteral("*.ttf")});
    while (fonts.hasNext())
        QFontDatabase::addApplicationFont(fonts.next());

    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/qt/qml"));
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
                     &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);

    // Expose engine objects here before loading, e.g.:
    //   engine.rootContext()->setContextProperty("timelineModel", &timelineModel);
    engine.load(QUrl(QStringLiteral("qrc:/qt/qml/FilmDraftApp/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;

    // Developer check: FILMDRAFT_SHOT=<file.png> saves the window once it has drawn, then quits (works with
    // QT_QPA_PLATFORM=offscreen, so builds can be checked without a screen).
    const QString shot = qEnvironmentVariable("FILMDRAFT_SHOT");
    if (!shot.isEmpty()) {
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        if (!window) return 2;
        QTimer::singleShot(1500, &app, [window, shot] {
            const bool ok = window->grabWindow().save(shot);
            QCoreApplication::exit(ok ? 0 : 3);
        });
    }

    return app.exec();
}
