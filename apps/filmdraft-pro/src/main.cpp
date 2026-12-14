// FilmDraft Pro: application entry.
// Registers the interface fonts (Barlow, Azeret Mono, Vazirmatn), sets the app icon,
// shows the start-up screen (Splash.qml, its own file), exposes the engine as "fdEngine",
// loads Main.qml from the FilmDraftApp module, then swaps the start-up screen for the main window.

#include <QDirIterator>
#include <QElapsedTimer>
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
    // Sharp on 1080p, 2K and 4K: follow Windows' exact scale (125 %, 150 %, 175 %...) instead of rounding
    // it, so text and shapes are drawn at the screen's real density, never stretched.
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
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

    // ── start-up screen: shown first, before the engine and the interface load
    QElapsedTimer shownFor;
    shownFor.start();
    QQmlApplicationEngine splashEngine;
    splashEngine.load(QUrl(QStringLiteral("qrc:/qt/qml/FilmDraftApp/Splash.qml")));
    QObject *splash = splashEngine.rootObjects().isEmpty() ? nullptr : splashEngine.rootObjects().first();
    auto step = [&](const char *status, double progress) {
        if (!splash) return;
        splash->setProperty("status", QString::fromUtf8(status));
        splash->setProperty("progress", progress);
        QCoreApplication::processEvents();
    };
    step("Initializing Draft Core…", 0.30);

    // Developer check: FILMDRAFT_SPLASH_SHOT=<file.png> saves the start-up screen, then quits.
    const QString splashShot = qEnvironmentVariable("FILMDRAFT_SPLASH_SHOT");
    if (!splashShot.isEmpty()) {
        auto* w = qobject_cast<QQuickWindow*>(splash);
        if (!w) return 2;
        QTimer::singleShot(1200, &app, [w, splashShot] {
            QCoreApplication::exit(w->grabWindow().save(splashShot) ? 0 : 3);
        });
        return app.exec();
    }

    LoggingEngine filmEngine;   // your engine here
    step("Loading interface…", 0.60);

    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/qt/qml"));
    engine.rootContext()->setContextProperty(QStringLiteral("fdEngine"), &filmEngine);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
                     &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);

    // The main window is created hidden and shown once the start-up screen has had its moment.
    engine.setInitialProperties({{QStringLiteral("visible"), false}});
    engine.load(QUrl(QStringLiteral("qrc:/qt/qml/FilmDraftApp/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (!window) return 2;
    step("Ready", 1.0);

    // At least ~1.5 s on screen so it reads as a start-up screen, not a flicker.
    const qint64 wait = qMax<qint64>(0, 1500 - shownFor.elapsed());
    QTimer::singleShot(wait, &app, [window, splash] {
        window->show();
        window->raise();
        window->requestActivate();
        if (auto* w = qobject_cast<QQuickWindow*>(splash)) w->close();
    });

    // Developer check: FILMDRAFT_SHOT=<file.png> saves the main window once it has drawn, then quits (works with
    // QT_QPA_PLATFORM=offscreen, so builds can be checked without a screen).
    const QString shot = qEnvironmentVariable("FILMDRAFT_SHOT");
    if (!shot.isEmpty()) {
        QTimer::singleShot(wait + 2000, &app, [window, shot] {
            const bool ok = window->grabWindow().save(shot);
            QCoreApplication::exit(ok ? 0 : 3);
        });
    }

    return app.exec();
}
