// FilmDraft Pro: application entry.
// The engine is Draft Core (QassimzDraftCore library, C API); DraftCoreEngine turns interface commands into engine calls.
// Registers the interface fonts (ZT Nature, Vazirmatn), sets the app icon,
// shows the start-up screen (Splash.qml, its own file), exposes the engine as "fdEngine",
// loads Main.qml from the FilmDraftApp module, then swaps the start-up screen for the main window.

#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QStandardPaths>
#include <QElapsedTimer>
#include <QFile>
#include <QSettings>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFont>
#include <QFontDatabase>
#include <QApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QtQml/QQmlExtensionPlugin>

#include "DraftCoreEngine.h"
#include "qassimz/draft.h"

Q_IMPORT_QML_PLUGIN(FilmDraftPlugin)

int main(int argc, char *argv[])
{
    // Sharp on 1080p, 2K and 4K: follow Windows' exact scale (125 %, 150 %, 175 %...) instead of rounding
    // it, so text and shapes are drawn at the screen's real density, never stretched.
    QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication app(argc, argv);   // Widgets only for the system file and message dialogs
    QApplication::setOrganizationName(QStringLiteral("EffectDraft"));
    QApplication::setApplicationName(QStringLiteral("FilmDraft Pro"));
    QApplication::setApplicationVersion(QStringLiteral(FILMDRAFT_VERSION));
#ifdef _WIN32
    // Crash reports (Draft Core, from qassimz-core's diagnostics): a crash leaves a minidump and a readable
    // report in %LOCALAPPDATA%\EffectDraft\FilmDraft Pro\Crashes instead of vanishing without a trace.
    {
        const QString crashes = QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QStringLiteral("Crashes"));
        if (!qd_crash_reports_enable(QDir::toNativeSeparators(crashes).toUtf8().constData(), "filmdraft", 10))
            qWarning() << "crash reports are off:" << qd_last_error();
    }
#endif
    // Developer checks (FILMDRAFT_SCRIPT) keep their own settings, so their throw-away projects never reach
    // the person's Recent list.
    if (qEnvironmentVariableIsSet("FILMDRAFT_SCRIPT"))
        QApplication::setApplicationName(QStringLiteral("FilmDraft Pro Checks"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/assets/brand/filmdraftpro-appicon-256.png")));

    // The controls draw themselves; Basic keeps the platform style out of ScrollBars and Popups.
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QDirIterator fonts(QStringLiteral(":/fonts"), {QStringLiteral("*.ttf")});
    while (fonts.hasNext())
        QFontDatabase::addApplicationFont(fonts.next());
    // Arabic text in any ZT Nature field is drawn with Vazirmatn (ZT Nature has no Arabic letters).
    QFont::insertSubstitution(QStringLiteral("ZT Nature"), QStringLiteral("Vazirmatn"));
    QFont uiFont(QStringLiteral("ZT Nature"));
    uiFont.setPixelSize(13);
    QApplication::setFont(uiFont);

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

    DraftCoreEngine filmEngine;   // Draft Core, through its C API
    step("Loading interface…", 0.60);

    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/qt/qml"));
    engine.addImageProvider(QStringLiteral("fdthumb"), new ThumbnailProvider);   // the engine owns it
    engine.rootContext()->setContextProperty(QStringLiteral("fdEngine"), &filmEngine);
    // Colours and sizes: the design tokens built into the engine, for the saved theme (Theme.qml reads them).
    filmEngine.applyTheme(engine.rootContext(), QSettings().value(QStringLiteral("theme"), QStringLiteral("dark")).toString());
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
                     &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);

    // The main window is created hidden and shown once the start-up screen has had its moment.
    engine.setInitialProperties({{QStringLiteral("visible"), false}});
    engine.load(QUrl(QStringLiteral("qrc:/qt/qml/FilmDraftApp/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (!window) return 2;
    // Developer check: FILMDRAFT_DEMO=1 shows the interface's sample data (no project, engine not attached),
    // opened on the Edit workspace, for looking at the panels themselves.
    if (qEnvironmentVariableIsSet("FILMDRAFT_DEMO")) { window->setProperty("hasProject", true); window->setProperty("showHome", false); }
    else filmEngine.attachWindow(window);
    step("Ready", 1.0);

    // At least ~1.5 s on screen so it reads as a start-up screen, not a flicker.
    const qint64 wait = qMax<qint64>(0, 1500 - shownFor.elapsed());
    QTimer::singleShot(wait, &app, [window, splash] {
        window->show();
        window->raise();
        window->requestActivate();
        if (auto* w = qobject_cast<QQuickWindow*>(splash)) w->close();
    });

    // A project given on the command line (double-click on a .qdmovie, through the installer's file association)
    // opens once the window is up.
    for (const QString &arg : app.arguments().mid(1)) {
        if (arg.startsWith('-') || !arg.endsWith(QStringLiteral(".qdmovie"), Qt::CaseInsensitive) || !QFile::exists(arg)) continue;
        QTimer::singleShot(wait + 100, &app, [&filmEngine, arg] { filmEngine.execute(QStringLiteral("project.open"), {{QStringLiteral("path"), arg}}); });
        break;
    }

    // Developer check: FILMDRAFT_SCRIPT=<file.json> runs interface commands in order once the window is up,
    // e.g. [["project.create", {"name": "Test", "location": "/tmp"}], ["media.import", {"files": ["/tmp/a.mp4"]}]].
    const QString script = qEnvironmentVariable("FILMDRAFT_SCRIPT");
    if (!script.isEmpty()) {
        QFile f(script);
        const QJsonArray steps = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).array() : QJsonArray();
        QTimer::singleShot(wait + 300, &app, [&filmEngine, steps] {
            for (const auto &st : steps)
                filmEngine.execute(st.toArray().at(0).toString(), st.toArray().at(1).toObject().toVariantMap());
        });
    }

    // Developer check: FILMDRAFT_SHOT=<file.png> saves the main window once it has drawn, then quits (works with
    // QT_QPA_PLATFORM=offscreen, so builds can be checked without a screen).
    const QString shot = qEnvironmentVariable("FILMDRAFT_SHOT");
    if (!shot.isEmpty()) {
        QTimer::singleShot(wait + (script.isEmpty() ? 2000 : 4000), &app, [window, shot] {
            const bool ok = window->grabWindow().save(shot);
            QCoreApplication::exit(ok ? 0 : 3);
        });
    }

    return app.exec();
}
