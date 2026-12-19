#include "DraftCoreEngine.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QDateTime>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QQmlContext>
#include <QPushButton>
#include <QQuickWindow>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

#include "qassimz/draft.h"
#include "DraftMonitor.h"

#include <QRegularExpression>

namespace {

constexpr int kMaxRecent = 12;
const char *kProjectFilter = "FilmDraft Pro projects (*.qdmovie *.qdraft *.json)";

// Label names in the interface's order (Theme.labels); the engine stores 1-based indexes, 0 = default.
const QStringList kLabels = {"blue", "seafoam", "purple", "celery", "turquoise", "fuchsia", "orange", "yellow", "magenta"};

struct Template { const char *name; int w, h, fpsNum, fpsDen; };
const Template kTemplates[] = {
    {"Blank 16:9", 3840, 2160, 25, 1}, {"Documentary", 3840, 2160, 25, 1}, {"Vertical 9:16", 1080, 1920, 30, 1},
    {"Square 1:1", 1080, 1080, 30, 1}, {"Interview", 1920, 1080, 25, 1}, {"Cinema 2.39:1", 4096, 1716, 24, 1},
};

QJsonObject parseObject(const char *json)
{
    return json ? QJsonDocument::fromJson(QByteArray(json)).object() : QJsonObject();
}

// HH:MM:SS:FF at the given rate (non-drop); audio and stills use 25.
QString timecode(double seconds, double fps)
{
    if (fps <= 0) fps = 25;
    const int rate = int(std::lround(fps));
    const qint64 frames = qint64(std::floor(seconds * fps + 1e-6));
    const qint64 f = frames % rate, s = frames / rate;
    return QStringLiteral("%1:%2:%3:%4").arg(s / 3600, 2, 10, QChar('0')).arg((s / 60) % 60, 2, 10, QChar('0'))
        .arg(s % 60, 2, 10, QChar('0')).arg(f, 2, 10, QChar('0'));
}

// Premiere's Recent column: "just now", "today", "yesterday", "last week", "last month", "3 months ago"...
QString whenText(const QDateTime &t)
{
    const qint64 secs = t.secsTo(QDateTime::currentDateTime());
    const qint64 days = t.date().daysTo(QDate::currentDate());
    if (secs < 120) return QStringLiteral("just now");
    if (days == 0) return QStringLiteral("today");
    if (days == 1) return QStringLiteral("yesterday");
    if (days < 7) return QStringLiteral("%1 days ago").arg(days);
    if (days < 14) return QStringLiteral("last week");
    if (days < 31) return QStringLiteral("%1 weeks ago").arg(days / 7);
    if (days < 62) return QStringLiteral("last month");
    if (days < 365) return QStringLiteral("%1 months ago").arg(days / 30);
    return days < 730 ? QStringLiteral("last year") : QStringLiteral("%1 years ago").arg(days / 365);
}

QString sizeText(qint64 bytes)
{
    if (bytes < 1024 * 1024) return QStringLiteral("%1 KB").arg(std::max<qint64>(1, (bytes + 512) / 1024));
    return QStringLiteral("%1 MB").arg(double(bytes) / (1024.0 * 1024.0), 0, 'f', 1);
}

QObject *child(QObject *o, const QString &name)
{
    return o ? o->property(name.toUtf8().constData()).value<QObject *>() : nullptr;
}

} // namespace

// ---------------------------------------------------------------- thumbnails
ThumbnailProvider::ThumbnailProvider()
    : QQuickImageProvider(QQuickImageProvider::Image, QQuickImageProvider::ForceAsynchronousImageLoading) {}

QString ThumbnailProvider::urlFor(const QString &path, double seconds)
{
    QString url = QStringLiteral("image://fdthumb/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
    if (seconds >= 0) url += QStringLiteral("@") + QString::number(seconds, 'f', 3);
    return url;
}

QImage ThumbnailProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    QString enc = id;
    double t = -1;
    if (const int at = id.lastIndexOf('@'); at > 0) { t = id.mid(at + 1).toDouble(); enc = id.left(at); }
    const QByteArray path = QUrl::fromPercentEncoding(enc.toLatin1()).toUtf8();
    const int maxW = requestedSize.width() > 0 ? requestedSize.width() : 480;
    const int maxH = requestedSize.height() > 0 ? requestedSize.height() : 270;
    if (t < 0) {  // a frame a little way in reads better than a black first frame
        qd_media_info info{};
        t = qd_media_probe(path.constData(), &info) && info.duration > 1 ? std::min(info.duration * 0.15, 5.0) : 0;
    }
    int w = 0, h = 0;
    if (!qd_media_thumbnail(path.constData(), t, maxW, maxH, nullptr, 0, &w, &h)) return {};
    QImage img(w, h, QImage::Format_RGBA8888);
    if (!qd_media_thumbnail(path.constData(), t, maxW, maxH, img.bits(), int(img.bytesPerLine()), &w, &h)) return {};
    if (size) *size = img.size();
    return img;
}

// ---------------------------------------------------------------- engine
DraftCoreEngine::DraftCoreEngine(QObject *parent) : FilmDraftEngine(parent)
{
    m_autosave = new QTimer(this);
    m_autosave->setSingleShot(true);
    m_autosave->setInterval(2000);
    connect(m_autosave, &QTimer::timeout, this, [this] { snapshotNow(); });
    m_viewerTick = new QTimer(this);
    m_viewerTick->setInterval(100);
    connect(m_viewerTick, &QTimer::timeout, this, [this] { refreshViewer(); });
}

DraftCoreEngine::~DraftCoreEngine()
{
    stopPlayback();
    if (m_project) qd_project_free(m_project);
    waitForSandbox();               // never leave the start running into a half-destroyed object
    if (m_sandboxOn) qd_sandbox_stop();
}

void DraftCoreEngine::attachWindow(QQuickWindow *window)
{
    m_window = window;
    if (window) window->installEventFilter(this);
    setProp("newProjectDialog.location", QDir::toNativeSeparators(defaultLocation()));
    setProp("newProjectDialog.projectName", "Untitled");
    // Effect plugins (qcore plugin ABI) from the user's plugins folder: before the Effects panel is filled
    // and before anything renders.
    const QString plugins = QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath("Plugins");
    if (qd_plugins_scan(QDir::toNativeSeparators(plugins).toUtf8().constData()) != 1)
        qWarning() << "plugins:" << lastError();
#ifdef _WIN32
    // Adobe effects the user put in "Adobe Plugins" (each one runs in its own qd-aex-host.exe).
    const QString adobe = QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath("Adobe Plugins");
    if (qd_adobe_effects_scan(QDir::toNativeSeparators(adobe).toUtf8().constData()) != 1)
        qWarning() << "Adobe effects:" << lastError();
#endif
    refreshAll();
    startRecovery();
    startSandbox();
}

// ---------------------------------------------------------------- crash recovery
// Starting the isolated worker waits for a process to come up: the supervisor's start() returns only once the
// worker is running, and MediaSandbox::start() then waits up to 20 s for that first outcome. Doing it here, on
// the thread that draws, meant the start-up screen froze at 60 % and the main window could not appear until the
// wait was over (attachWindow runs before app.exec(), so nothing repainted). It runs on its own thread instead;
// importMedia waits for it before this process opens a file, which is the only place the order matters.
void DraftCoreEngine::startSandbox()
{
#ifdef _WIN32
    if (m_sandboxThread.joinable()) return;   // already started or starting
    const QString dir = QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath("Sandbox");
    const QByteArray native = QDir::toNativeSeparators(dir).toUtf8();
    m_sandboxThread = std::thread([this, native] {
        const int ok = qd_sandbox_start(native.constData());
        m_sandboxOn = ok == 1;
        // qd_last_error() is per-thread and was set on this one by the call above.
        if (ok != 1) qWarning() << "isolated media check is off:" << QString::fromUtf8(qd_last_error());
    });
#endif
}

void DraftCoreEngine::waitForSandbox()
{
    // A file must not be read here before the isolated worker has looked at it, so an import waits for the start
    // that began at launch. It has normally finished long before anyone imports; the wait is the rare case.
    if (m_sandboxThread.joinable()) m_sandboxThread.join();
}

void DraftCoreEngine::startRecovery()
{
    const QString dir = QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath("Recovery");
    QDir().mkpath(dir);
    m_recoveryOn = qd_recovery_open(QDir::toNativeSeparators(dir).toUtf8().constData()) == 1;
    if (!m_recoveryOn) { qWarning() << "crash recovery is off:" << lastError(); return; }
    // Developer checks run unattended: never stop them with a question.
    if (qEnvironmentVariableIsSet("FILMDRAFT_SCRIPT") || qEnvironmentVariableIsSet("FILMDRAFT_SHOT")) return;
    QTimer::singleShot(0, this, [this] { offerRecovery(); });
}

void DraftCoreEngine::offerRecovery()
{
    const QJsonArray left = QJsonDocument::fromJson(qd_recovery_pending_json()).array();
    if (left.isEmpty() || m_project) return;
    // The newest first; any others stay and are offered on the next launch (one project is open at a time).
    const QJsonObject e = left.first().toObject();
    const QString key = e.value("key").toString();
    const QString name = e.value("name").toString();
    const QString path = e.value("project").toString();
    const QString when = QDateTime::fromMSecsSinceEpoch(qint64(e.value("time").toDouble())).toString("d MMM yyyy, h:mm AP");
    QMessageBox box(QMessageBox::Warning, "FilmDraft Pro",
                    "FilmDraft Pro closed before \"" + name + "\" was saved.",
                    QMessageBox::NoButton);
    box.setInformativeText("Unsaved changes from " + when + " can be recovered." +
                           (path.isEmpty() ? QString() : "\n\n" + QDir::toNativeSeparators(path)));
    QPushButton *recover = box.addButton("Recover", QMessageBox::AcceptRole);
    QPushButton *discard = box.addButton("Discard", QMessageBox::DestructiveRole);
    box.addButton("Later", QMessageBox::RejectRole);
    box.setDefaultButton(recover);
    box.exec();
    if (box.clickedButton() == discard) { qd_recovery_done(key.toUtf8().constData()); return; }
    if (box.clickedButton() != recover) return;
    qd_project *p = qd_recovery_restore(key.toUtf8().constData());
    if (!p) { QMessageBox::warning(nullptr, "FilmDraft Pro", "Cannot recover \"" + name + "\"\n\n" + lastError()); return; }
    m_project = p;
    m_path = path;                  // saving writes the recovered work back to where the project was
    m_recoveryKey = key;            // the record stays open until it is saved or discarded
    m_dirty = true;
    m_currentBin.clear();
    showHome(false);
    refreshAll();
}

void DraftCoreEngine::setRecoveryKey()
{
    m_recoveryKey = m_path.isEmpty() ? "untitled-" + QUuid::createUuid().toString(QUuid::WithoutBraces)
                                     : QFileInfo(m_path).absoluteFilePath();
}

void DraftCoreEngine::snapshotNow()
{
    if (!m_recoveryOn || !m_project || !m_dirty) return;
    if (m_recoveryKey.isEmpty()) setRecoveryKey();
    if (!qd_recovery_snapshot(m_project, m_recoveryKey.toUtf8().constData(), m_path.toUtf8().constData()))
        qWarning() << "recovery copy failed:" << lastError();
}

void DraftCoreEngine::recoveryDone()
{
    m_autosave->stop();
    if (m_recoveryOn && !m_recoveryKey.isEmpty()) qd_recovery_done(m_recoveryKey.toUtf8().constData());
}

bool DraftCoreEngine::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window && event->type() == QEvent::Close && !maybeSave()) {
        event->ignore();
        return true;
    }
    return FilmDraftEngine::eventFilter(watched, event);
}

void DraftCoreEngine::execute(const QString &id, const QVariantMap &args)
{
    if (id == "project.create") newProject(args);
    else if (id == "project.open") {
        const QString name = args.value("name").toString();
        const QString path = args.value("path").toString();
        if (!path.isEmpty()) openProject(path);
        else if (!name.isEmpty() && QFileInfo(name).isFile()) openProject(name);   // the home screen sends the file
        else if (!name.isEmpty()) {
            // a recent project, by the name shown on the home screen
            QSettings st;
            QString found;
            for (const QVariant &v : st.value("recentProjects").toList())
                if (QFileInfo(v.toString()).completeBaseName() == name) { found = v.toString(); break; }
            if (found.isEmpty()) { showHome(true); QMessageBox::warning(nullptr, "FilmDraft Pro", "\"" + name + "\" is not in the recent list."); }
            else openProject(found);
        } else openProjectDialog();
    }
    else if (id == "project.openDialog") openProjectDialog();
    else if (id == "project.save") save();
    else if (id == "project.saveAs") saveAs();
    else if (id == "project.saveCopy") saveAs(true);
    else if (id == "project.close") closeProject();
    else if (id == "project.chooseLocation") chooseLocation();
    else if (id == "app.quit") { if (m_window) m_window->close(); }
    else if (id == "media.import") {
        QStringList files;
        for (const QVariant &f : args.value("files").toList()) {
            QString path = f.toString();
            if (path.startsWith("file:")) path = QUrl(path).toLocalFile();   // dragged in from Explorer
            if (QFileInfo::exists(path)) files << path;
        }
        if (!args.value("files").toList().isEmpty() && files.isEmpty()) return;   // dropped nothing usable
        importMedia(files);
    }
    else if (id == "timeline.newFromFiles") {
        // The sequence itself comes with the timeline stage; for now the dropped files go into the project.
        QVariantMap a = args;
        execute("media.import", a);
    }
    else if (id == "media.newBin") newBin();
    else if (id == "media.openBin") openBin(args);
    else if (id == "media.clear") clearSelected();
    else if (id == "media.setLabel") setLabel(args);
    else if (id == "media.revealFile") {
        const int i = prop("editWorkspace.media.currentIndex").toInt();
        const QVariantList clips = prop("editWorkspace.media.clips").toList();
        if (i >= 0 && i < clips.size())
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(clips[i].toMap().value("path").toString()).absolutePath()));
    }
    else if (id == "prefs.set" && args.value("key").toString() == "Theme") applyTheme(m_context, args.value("value").toString());
    else if (id.startsWith("playback.")) playbackCommand(id, args);
    // Developer checks only (FILMDRAFT_SCRIPT): set an interface property, as a click would (e.g. select a clip).
    else if (id == "dev.setProp" && qEnvironmentVariableIsSet("FILMDRAFT_SCRIPT")) setProp(args.value("path").toString(), args.value("value"));
    else if (id == "dev.wait" && qEnvironmentVariableIsSet("FILMDRAFT_SCRIPT")) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < args.value("ms").toInt()) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    else if (id == "timeline.create") createSequence(args);
    else if (id == "timeline.insert") placeSelectedMedia(true);
    else if (id == "timeline.overwrite") placeSelectedMedia(false);
    else if (id == "timeline.newFromClip") { createSequence(QVariantMap{{"fromSelectedClip", true}}); placeSelectedMedia(false); }
    else if (id == "edit.undo") undoRedo(true);
    else if (id == "edit.redo") undoRedo(false);
    else {
        const auto json = QJsonDocument(QJsonObject::fromVariantMap(args)).toJson(QJsonDocument::Compact);
        qInfo().noquote() << "engine (not connected yet):" << id << json;
    }
}

void DraftCoreEngine::applyTheme(QQmlContext *context, const QString &theme)
{
    m_context = context;
    QString name = theme.toLower();
    const char *json = qd_ui_tokens_json(name.toUtf8().constData());
    if (!json) { name = "dark"; json = qd_ui_tokens_json("dark"); }
    if (!json || !context) return;
    context->setContextProperty(QStringLiteral("fdTokens"), QJsonDocument::fromJson(QByteArray(json)).object().toVariantMap());
    QSettings().setValue("theme", name);
}

// ---------------------------------------------------------------- projects
QString DraftCoreEngine::defaultLocation() const
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath("FilmDraft Pro");
}

void DraftCoreEngine::chooseLocation()
{
    const QString start = prop("newProjectDialog.location").toString();
    const QString dir = QFileDialog::getExistingDirectory(nullptr, "Project location", start.isEmpty() ? defaultLocation() : start);
    if (!dir.isEmpty()) setProp("newProjectDialog.location", QDir::toNativeSeparators(dir));
}

void DraftCoreEngine::newProject(const QVariantMap &args)
{
    if (!closeProject()) return;
    QString name = args.value("name").toString().trimmed();
    if (name.isEmpty()) name = "Untitled";
    QString location = args.value("location").toString().trimmed();
    if (location.isEmpty()) location = defaultLocation();
    QDir dir(location);
    if (!dir.exists() && !dir.mkpath(".")) {
        QMessageBox::warning(nullptr, "FilmDraft Pro", "Cannot create the folder\n" + location);
        showHome(true);
        return;
    }
    const QString path = dir.filePath(name + ".qdmovie");
    if (QFileInfo::exists(path) &&
        QMessageBox::question(nullptr, "FilmDraft Pro", "\"" + QFileInfo(path).fileName() + "\" already exists in this folder.\nReplace it?")
            != QMessageBox::Yes) {
        showHome(true);
        return;
    }

    m_project = qd_project_new(name.toUtf8().constData());
    const QString tpl = args.value("template").toString();
    const Template *t = &kTemplates[1];
    for (const Template &c : kTemplates)
        if (tpl == c.name) t = &c;
    // Like Premiere, a new project has no sequence yet: the first one is made when media is dropped on the
    // timeline or with New Sequence. The chosen template is remembered for that first sequence.
    m_template = QString::fromUtf8(t->name);
    m_currentBin.clear();
    // Premiere writes the project file as soon as it is created.
    if (!writeTo(path)) { qd_project_free(m_project); m_project = nullptr; showHome(true); refreshAll(); return; }
    m_path = path;
    m_dirty = false;
    addRecent(path);
    showHome(false);
    setRecoveryKey();
    refreshAll();
    if (args.value("importNow").toBool()) importMedia({});
}

void DraftCoreEngine::openProjectDialog()
{
    QSettings st;
    const QString start = st.value("lastProjectFolder", defaultLocation()).toString();
    const QString path = QFileDialog::getOpenFileName(nullptr, "Open project", start, kProjectFilter);
    if (!path.isEmpty()) openProject(path);
    else if (!m_project) showHome(true);
}

void DraftCoreEngine::openProject(const QString &path)
{
    if (m_project && QFileInfo(path) == QFileInfo(m_path)) { showHome(false); return; }  // already open
    if (!closeProject()) return;
    qd_project *p = qd_project_open(path.toUtf8().constData());
    if (!p) {
        QMessageBox::warning(nullptr, "FilmDraft Pro", "Cannot open \"" + QFileInfo(path).fileName() + "\"\n\n" + lastError());
        showHome(true);
        refreshAll();
        return;
    }
    m_project = p;
    m_path = path;
    m_dirty = false;
    setRecoveryKey();
    m_currentBin.clear();
    QSettings().setValue("lastProjectFolder", QFileInfo(path).absolutePath());
    addRecent(path);
    showHome(false);
    refreshAll();
}

bool DraftCoreEngine::writeTo(const QString &path)
{
    if (!qd_project_save(m_project, path.toUtf8().constData(), QD_DOC_MOVIE, 0)) {
        QMessageBox::warning(nullptr, "FilmDraft Pro", "Cannot save \"" + QFileInfo(path).fileName() + "\"\n\n" + lastError());
        return false;
    }
    return true;
}

bool DraftCoreEngine::save()
{
    if (!m_project) return true;
    if (m_path.isEmpty()) return saveAs();
    if (!writeTo(m_path)) return false;
    m_dirty = false;
    recoveryDone();
    addRecent(m_path);
    refreshHeader();
    return true;
}

bool DraftCoreEngine::saveAs(bool copyOnly)
{
    if (!m_project) return true;
    const QString name = QString::fromUtf8(qd_project_name(m_project));
    const QString start = m_path.isEmpty() ? QDir(defaultLocation()).filePath(name + ".qdmovie")
                                           : (copyOnly ? QFileInfo(m_path).absolutePath() + "/" + name + " copy.qdmovie" : m_path);
    QString path = QFileDialog::getSaveFileName(nullptr, copyOnly ? "Save a copy" : "Save project as", start, kProjectFilter);
    if (path.isEmpty()) return false;
    if (QFileInfo(path).suffix().isEmpty()) path += ".qdmovie";
    if (!writeTo(path)) return false;
    if (copyOnly) return true;
    m_path = path;
    m_dirty = false;
    recoveryDone();
    setRecoveryKey();
    const QString base = QFileInfo(path).completeBaseName();
    qd_project_set_name(m_project, base.toUtf8().constData());  // Premiere names the project after its file
    addRecent(path);
    refreshHeader();
    refreshPanel();
    return true;
}

bool DraftCoreEngine::maybeSave()
{
    if (!m_project || !m_dirty) return true;
    const QString name = QString::fromUtf8(qd_project_name(m_project));
    const auto r = QMessageBox::question(nullptr, "FilmDraft Pro", "Save changes to \"" + name + "\" before closing?",
                                         QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (r == QMessageBox::Cancel) return false;
    if (r == QMessageBox::Save) return save();
    recoveryDone();                 // Don't Save: the user chose to drop these changes
    return true;
}

bool DraftCoreEngine::closeProject()
{
    if (!m_project) return true;
    if (!maybeSave()) return false;
    stopPlayback();
    qd_project_free(m_project);
    m_project = nullptr;
    m_path.clear();
    m_dirty = false;
    m_currentBin.clear();
    showHome(true);
    refreshAll();
    return true;
}

// ---------------------------------------------------------------- project panel
void DraftCoreEngine::importMedia(QStringList files)
{
    if (!m_project) return;
    if (files.isEmpty()) {
        QSettings st;
        files = QFileDialog::getOpenFileNames(nullptr, "Import", st.value("lastImportFolder", QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)).toString(),
                                              "Media (*.mp4 *.mov *.mxf *.mkv *.avi *.webm *.m4v *.mts *.m2ts *.mpg *.wav *.mp3 *.aac *.m4a *.flac *.ogg "
                                              "*.aif *.aiff *.png *.jpg *.jpeg *.tif *.tiff *.webp *.exr *.bmp *.psd);;All files (*)");
        if (files.isEmpty()) return;
        st.setValue("lastImportFolder", QFileInfo(files.first()).absolutePath());
    }
    // Isolated check first (Windows): each file is opened by the sandboxed worker before this process reads it.
    // A file that crashes or hangs the worker never reaches the in-process import; anything else goes on (a kind
    // of file the worker does not decode yet is not a danger sign).
    QStringList blocked;
    waitForSandbox();               // the isolated check has to have settled before this process reads anything
    if (m_sandboxOn) {
        QStringList safe;
        for (const QString &f : files) {
            qd_sandbox_frame frame{};
            const int v = qd_sandbox_first_frame(QDir::toNativeSeparators(f).toUtf8().constData(), &frame);
            if (v == QD_SANDBOX_CRASHED) {
                blocked << QFileInfo(f).fileName() + ": " + QString::fromUtf8(frame.reason ? frame.reason : "");
                qWarning() << "import blocked by the isolated check:" << f << frame.reason;
            } else {
                safe << f;
            }
        }
        files = safe;
    }
    if (!blocked.isEmpty())
        QMessageBox::warning(nullptr, "Import",
                             QString("%1 file(s) were not imported: opening them made the isolated media checker stop. "
                                     "They may be damaged or crafted to attack the program.\n\n").arg(blocked.size()) +
                                 blocked.join("\n"));
    if (files.isEmpty()) return;
    std::vector<QByteArray> utf8;
    std::vector<const char *> ptrs;
    for (const QString &f : files) utf8.push_back(QDir::toNativeSeparators(f).toUtf8());
    for (const QByteArray &b : utf8) ptrs.push_back(b.constData());
    const char *rep = qd_media_import(m_project, ptrs.data(), int(ptrs.size()), m_currentBin.toULongLong());
    if (!rep) { QMessageBox::warning(nullptr, "Import", lastError()); return; }
    const QJsonObject r = parseObject(rep);
    if (!r.value("imported").toArray().isEmpty()) changed();
    const QJsonArray failed = r.value("failed").toArray();
    if (!failed.isEmpty()) {
        QString text;
        for (const auto &f : failed)
            text += QFileInfo(f.toObject().value("path").toString()).fileName() + ": " + f.toObject().value("reason").toString() + "\n";
        QMessageBox::warning(nullptr, "Import",
                             QString("%1 of %2 files could not be imported.\n\n").arg(failed.size()).arg(files.size()) + text.trimmed());
    }
}

void DraftCoreEngine::newBin()
{
    if (!m_project) return;
    if (qd_bin_add(m_project, nullptr, m_currentBin.toULongLong())) changed();
    else QMessageBox::warning(nullptr, "New bin", lastError());
}

void DraftCoreEngine::openBin(const QVariantMap &args)
{
    m_currentBin = args.value("id").toString();
    if (m_currentBin == "0") m_currentBin.clear();
    refreshPanel();
}

void DraftCoreEngine::clearSelected()
{
    if (!m_project) return;
    const int i = prop("editWorkspace.media.currentIndex").toInt();
    if (i < 0 || i >= m_shownIds.size()) return;
    const qd_id id = m_shownIds[i].toULongLong();
    if (qd_panel_remove(m_project, &id, 1)) changed();
}

void DraftCoreEngine::setLabel(const QVariantMap &args)
{
    if (!m_project) return;
    const int i = prop("editWorkspace.media.currentIndex").toInt();
    if (i < 0 || i >= m_shownIds.size()) return;
    const qd_id id = m_shownIds[i].toULongLong();
    const int label = int(kLabels.indexOf(args.value("label").toString())) + 1;
    if (qd_panel_set_label(m_project, &id, 1, label)) changed();
}

void DraftCoreEngine::undoRedo(bool undo)
{
    if (!m_project) return;
    if (undo ? qd_undo(m_project) : qd_redo(m_project)) changed();
}

// ---------------------------------------------------------------- state -> interface
QString DraftCoreEngine::lastError() const { return QString::fromUtf8(qd_last_error()); }

void DraftCoreEngine::changed()
{
    m_dirty = true;
    if (m_recoveryOn) m_autosave->start();
    refreshHeader();
    refreshPanel();
}

void DraftCoreEngine::showHome(bool on) { setProp("showHome", on); }

QVariant DraftCoreEngine::prop(const QString &path) const
{
    QObject *o = m_window;
    const QStringList parts = path.split('.');
    for (int i = 0; o && i < parts.size() - 1; ++i) o = child(o, parts[i]);
    return o ? o->property(parts.last().toUtf8().constData()) : QVariant();
}

void DraftCoreEngine::setProp(const QString &path, const QVariant &value)
{
    QObject *o = m_window;
    const QStringList parts = path.split('.');
    for (int i = 0; o && i < parts.size() - 1; ++i) o = child(o, parts[i]);
    if (!o || !o->setProperty(parts.last().toUtf8().constData(), value))
        qWarning() << "FilmDraft: cannot set" << path;
}

void DraftCoreEngine::refreshAll()
{
    setProp("hasProject", m_project != nullptr);
    refreshHeader();
    refreshPanel();
    refreshEdit();
    refreshRecent();
}

void DraftCoreEngine::refreshHeader()
{
    if (!m_window) return;
    if (!m_project) {
        setProp("headerBar.projectName", "");
        setProp("headerBar.timelineName", "");
        setProp("headerBar.saveState", "");
        m_window->setTitle("FilmDraft Pro");
        return;
    }
    const QJsonObject info = parseObject(qd_project_info_json(m_project));
    const QString name = info.value("name").toString();
    const QJsonArray seqs = info.value("sequences").toArray();
    setProp("headerBar.projectName", name);
    setProp("headerBar.timelineName", seqs.isEmpty() ? QString() : seqs.first().toObject().value("name").toString());
    setProp("headerBar.saveState", m_path.isEmpty() ? "Not saved" : m_dirty ? "Edited" : "Saved");
    // Like Premiere's title bar: program, then the project file, with * while there are unsaved changes.
    m_window->setTitle("FilmDraft Pro - " + (m_path.isEmpty() ? name : QDir::toNativeSeparators(m_path)) + (m_dirty ? " *" : ""));
    emit projectChanged(name);
}

void DraftCoreEngine::refreshPanel()
{
    m_shownIds.clear();
    if (!m_window) return;
    if (!m_project) {
        setProp("editWorkspace.media.bins", QVariantList());
        setProp("editWorkspace.media.clips", QVariantList());
        return;
    }
    const QJsonObject panel = parseObject(qd_panel_json(m_project));
    const QJsonArray bins = panel.value("bins").toArray(), items = panel.value("items").toArray();
    if (!m_currentBin.isEmpty()) {  // the open bin was cleared or undone away: back to the root
        bool found = false;
        for (const auto &b : bins) found = found || b.toObject().value("id").toString() == m_currentBin;
        if (!found) m_currentBin.clear();
    }

    // bins: the project itself, then every bin depth-first with its item count
    const QString projectName = QString::fromUtf8(qd_project_name(m_project));
    QVariantList binList;
    QString currentName = projectName;
    std::function<void(const QString &, int)> addBins = [&](const QString &parent, int depth) {
        for (const auto &bv : bins) {
            const QJsonObject b = bv.toObject();
            if (b.value("parent").toString() != parent) continue;
            const QString id = b.value("id").toString();
            int n = 0;
            for (const auto &iv : items) n += iv.toObject().value("bin").toString() == id;
            binList << QVariantMap{{"name", b.value("name").toString()}, {"depth", depth}, {"n", n}, {"open", true}, {"id", id}};
            if (id == m_currentBin) currentName = b.value("name").toString();
            addBins(id, depth + 1);
        }
    };
    int rootCount = 0;
    for (const auto &iv : items) rootCount += iv.toObject().value("bin").toString() == "0";
    binList << QVariantMap{{"name", projectName}, {"depth", 0}, {"n", rootCount}, {"open", true}, {"id", ""}};
    addBins("0", 1);

    // the open bin's media
    const QString want = m_currentBin.isEmpty() ? QStringLiteral("0") : m_currentBin;
    QVariantList clips;
    for (const auto &iv : items) {
        const QJsonObject m = iv.toObject();
        if (m.value("bin").toString() != want) continue;
        const bool online = m.value("online").toBool();
        const bool still = m.value("still").toBool(), video = m.value("hasVideo").toBool(), audio = m.value("hasAudio").toBool();
        const QString kind = !online ? "video" : still ? "image" : video ? "video" : "audio";
        const double fps = m.value("fps").toDouble(), dur = m.value("duration").toDouble();
        const int label = m.value("label").toInt();
        const QString size = video ? QString("%1×%2").arg(m.value("width").toInt()).arg(m.value("height").toInt()) : QString();
        const int ch = m.value("channels").toInt();
        const QString audioText = audio ? QString("%1 kHz · %2").arg(m.value("sampleRate").toInt() / 1000.0, 0, 'g', 3)
                                              .arg(ch == 1 ? "Mono" : ch == 2 ? "Stereo" : QString("%1 ch").arg(ch)) : QString();
        QString meta = !online ? QStringLiteral("Media offline") : video ? size + (fps > 0 ? QString(" · %1 fps").arg(fps, 0, 'f', fps == std::floor(fps) ? 0 : 2) : QString()) : audioText;
        const QString path = m.value("path").toString();
        clips << QVariantMap{
            {"id", m.value("id").toString()}, {"name", m.value("name").toString()}, {"path", path}, {"kind", kind},
            {"thumb", online && video ? ThumbnailProvider::urlFor(path) : QString()},
            {"scene", kind == "audio" ? "night" : "felucca"},
            {"duration", still ? QString("—") : timecode(dur, fps)}, {"meta", meta},
            {"label", label > 0 && label <= kLabels.size() ? kLabels[label - 1] : (kind == "audio" ? "seafoam" : kind == "image" ? "purple" : "blue")},
            {"fps", fps > 0 ? QString::number(fps, 'f', fps == std::floor(fps) ? 0 : 3) : QString()},
            {"start", still ? QString() : timecode(0, fps)}, {"end", still ? QString() : timecode(dur, fps)},
            {"video", size}, {"audio", audioText}, {"used", QString("—")}, {"online", online}};
        m_shownIds << m.value("id").toString();
    }
    setProp("editWorkspace.media.bins", binList);
    setProp("editWorkspace.media.currentBin", currentName);
    setProp("editWorkspace.media.clips", clips);
    if (prop("editWorkspace.media.currentIndex").toInt() >= clips.size()) setProp("editWorkspace.media.currentIndex", clips.isEmpty() ? -1 : clips.size() - 1);
}

// ---------------------------------------------------------------- playback (docs/PLAYBACK_OUTPUT.md, step B)
unsigned long long DraftCoreEngine::currentSequence() const
{
    return m_project ? qd_sequence_at(m_project, 0) : 0;
}

double DraftCoreEngine::playheadSeconds() const
{
    return m_playback ? qd_playback_position(m_playback) : 0.0;
}

void DraftCoreEngine::startPlayback()
{
    const unsigned long long seq = currentSequence();
    if (!seq) { stopPlayback(); return; }
    if (m_playback && m_playbackSeq == seq) return;
    stopPlayback();
    m_playback = qd_playback_create(m_project, seq, 0.5f);   // Half, Premiere's default playback resolution
    if (!m_playback) { qWarning() << "playback:" << lastError(); return; }
    m_playbackSeq = seq;
    m_audio = qd_audio_output_open(m_playback, nullptr);
    qInfo().noquote() << "audio output:" << qd_audio_output_stats_json(m_audio);
    if (m_window) {
        if (auto *slot = m_window->findChild<QQuickItem *>("programFrameSlot")) {
            if (!m_monitor) m_monitor = new DraftMonitor;
            m_monitor->setParentItem(slot);
            m_monitor->setSize(slot->size());
            connect(slot, &QQuickItem::widthChanged, m_monitor, [slot, this] { if (m_monitor) m_monitor->setWidth(slot->width()); });
            connect(slot, &QQuickItem::heightChanged, m_monitor, [slot, this] { if (m_monitor) m_monitor->setHeight(slot->height()); });
            m_monitor->setPlayback(m_playback);
        }
    }
    qd_playback_seek(m_playback, 0.0);
    m_viewerTick->start();
}

void DraftCoreEngine::stopPlayback()
{
    if (m_viewerTick) m_viewerTick->stop();
    if (m_monitor) {
        m_monitor->setPlayback(nullptr);
        m_monitor->setParentItem(nullptr);   // the viewer's placeholder comes back
    }
    if (m_audio) { qd_audio_output_close(m_audio); m_audio = nullptr; }
    if (m_playback) { qd_playback_free(m_playback); m_playback = nullptr; }
    m_playbackSeq = 0;
}

void DraftCoreEngine::playbackCommand(const QString &id, const QVariantMap &args)
{
    if (!m_playback) return;
    const double dur = qd_sequence_duration(m_project, m_playbackSeq);
    const double fps = std::max(1.0, prop("editWorkspace.viewer.fps").toDouble());
    if (id == "playback.toggle") {
        if (qd_playback_is_playing(m_playback)) qd_playback_pause(m_playback);
        else qd_playback_play(m_playback, 1.0);
    } else if (id == "playback.stepFrames") {
        qd_playback_step(m_playback, args.value("frames").toInt());
    } else if (id == "playback.seek") {
        // The viewer's scrub bar sends a fraction of the sequence; the timeline's playhead a fraction of the
        // ruler's span, which is at least a minute (refreshEdit).
        const bool fromViewer = prop("editWorkspace.viewer.progress").toDouble() == args.value("position").toDouble();
        const double span = fromViewer ? dur : std::max(dur, 60.0);
        qd_playback_seek(m_playback, std::clamp(args.value("position").toDouble(), 0.0, 1.0) * span);
    } else if (id == "playback.seekFrames") {
        qd_playback_seek(m_playback, args.value("frames").toDouble() / fps);
    } else if (id == "playback.toggleLoop") {
        const bool loop = !prop("editWorkspace.viewer.loop").toBool();
        qd_playback_set_loop(m_playback, loop ? 1 : 0);
    } else {
        qInfo().noquote() << "engine (not connected yet):" << id;
    }
    refreshViewer();
}

void DraftCoreEngine::refreshViewer()
{
    if (!m_playback || !m_project) return;
    const double fps = std::max(1.0, prop("editWorkspace.viewer.fps").toDouble());
    const double pos = qd_playback_position(m_playback), dur = qd_sequence_duration(m_project, m_playbackSeq);
    setProp("editWorkspace.viewer.frames", int(std::lround(pos * fps)));
    setProp("editWorkspace.viewer.progress", dur > 0 ? std::clamp(pos / dur, 0.0, 1.0) : 0.0);
    setProp("editWorkspace.viewer.playing", qd_playback_is_playing(m_playback) != 0);
    setProp("editWorkspace.viewer.droppedFrames",
            parseObject(qd_playback_stats_json(m_playback)).value("frames_dropped").toInt());
    setProp("editWorkspace.timeline.frames", int(std::lround(pos * fps)));
    setProp("editWorkspace.timeline.playhead", pos / std::max(dur, 60.0) > 1 ? 1.0 : pos / std::max(dur, 60.0));
}

void DraftCoreEngine::createSequence(const QVariantMap &args)
{
    if (!m_project) return;
    int w = 1920, h = 1080, fpsNum = 25, fpsDen = 1;
    QString name = args.value("name").toString().trimmed();
    if (args.value("fromSelectedClip").toBool()) {
        // New timeline from clip: the clip's own size and rate.
        const int i = prop("editWorkspace.media.currentIndex").toInt();
        const QVariantList clips = prop("editWorkspace.media.clips").toList();
        if (i < 0 || i >= clips.size()) return;
        const QString path = clips[i].toMap().value("path").toString();
        qd_media_info info{};
        if (qd_media_probe(path.toUtf8().constData(), &info) && info.has_video && info.width > 0) {
            w = info.width;
            h = info.height;
            if (info.fps > 0) { fpsNum = int(std::lround(info.fps * 1000)); fpsDen = 1000; }
        }
        if (name.isEmpty()) name = QFileInfo(path).completeBaseName();
    } else {
        // Presets are named like "UHD 2160p 25" or "HD 1080p 29.97": height and rate from the name.
        const QRegularExpressionMatch m = QRegularExpression(R"((\d{3,4})p\s+(\d+(?:\.\d+)?))").match(args.value("preset").toString());
        if (m.hasMatch()) {
            h = m.captured(1).toInt();
            w = h * 16 / 9;
            const double fps = m.captured(2).toDouble();
            fpsNum = int(std::lround(fps * 1000));
            fpsDen = 1000;
        } else {
            for (const Template &c : kTemplates)
                if (m_template == c.name) { w = c.w; h = c.h; fpsNum = c.fpsNum; fpsDen = c.fpsDen; }
        }
    }
    if (name.isEmpty()) name = "Sequence 01";
    const qd_id seq = qd_sequence_add(m_project, name.toUtf8().constData(), w, h, fpsNum, fpsDen);
    if (!seq) { QMessageBox::warning(nullptr, "FilmDraft Pro", "Cannot create the sequence.\n" + lastError()); return; }
    for (int i = 0; i < 3; ++i) qd_track_add(m_project, seq, QD_TRACK_VIDEO);
    for (int i = 0; i < 3; ++i) qd_track_add(m_project, seq, QD_TRACK_AUDIO);
    changed();
    refreshEdit();
}

void DraftCoreEngine::placeSelectedMedia(bool insert)
{
    if (!m_project) return;
    const int i = prop("editWorkspace.media.currentIndex").toInt();
    const QVariantList clips = prop("editWorkspace.media.clips").toList();
    if (i < 0 || i >= clips.size()) return;
    const QString path = clips[i].toMap().value("path").toString();
    if (!currentSequence()) createSequence(QVariantMap{{"fromSelectedClip", true}});
    const unsigned long long seq = currentSequence();
    if (!seq) return;
    qd_media_info info{};
    if (!qd_media_probe(path.toUtf8().constData(), &info) || info.duration <= 0) {
        QMessageBox::warning(nullptr, "FilmDraft Pro", "Cannot read " + QFileInfo(path).fileName() + "\n" + lastError());
        return;
    }
    // Targets: the first video and the first audio track (V1, A1), as the timeline shows them targeted.
    qd_id video = 0, audio = 0;
    const QJsonArray tracks = QJsonDocument::fromJson(QByteArray(qd_sequence_tracks_json(m_project, seq))).array();
    for (const auto &t : tracks) {
        const QJsonObject o = t.toObject();
        const qd_id tid = o.value("id").toString().toULongLong();
        if (o.value("kind").toString() == "video" && !video) video = tid;
        if (o.value("kind").toString() == "audio" && !audio) audio = tid;
    }
    if (!info.has_video) video = 0;
    if (!info.has_audio) audio = 0;
    qd_id ids[8];
    const QByteArray p = path.toUtf8();
    const int n = insert ? qd_edit_insert(m_project, seq, p.constData(), 0.0, info.duration, playheadSeconds(), video, audio, ids, 8)
                         : qd_edit_overwrite(m_project, seq, p.constData(), 0.0, info.duration, playheadSeconds(), video, audio, ids, 8);
    if (n < 0) { QMessageBox::warning(nullptr, "FilmDraft Pro", "Cannot place the clip.\n" + lastError()); return; }
    changed();
    refreshEdit();
}

void DraftCoreEngine::refreshEdit()
{
    if (!m_window || !m_project) return;
    const QJsonObject info = parseObject(qd_project_info_json(m_project));
    const QJsonArray seqs = info.value("sequences").toArray();
    QStringList names;
    for (const auto &s : seqs) names << s.toObject().value("name").toString();
    if (seqs.isEmpty()) {   // Premiere: Timeline "(no sequences)", Program "(no sequences)"
        stopPlayback();
        setProp("editWorkspace.timeline.timelines", QVariant(QStringList()));
        setProp("editWorkspace.timeline.tracks", QVariantList());
        setProp("editWorkspace.timeline.markers", QVariantList());
        setProp("editWorkspace.timeline.renderBar", QVariantList());
        setProp("editWorkspace.timeline.ticks", QVariantList());
        setProp("editWorkspace.timeline.frames", 0);
        setProp("editWorkspace.timeline.playhead", 0.0);
        setProp("editWorkspace.timeline.inPoint", 0.0);
        setProp("editWorkspace.timeline.outPoint", 0.0);
        setProp("editWorkspace.viewer.sourceClip", "");
        setProp("editWorkspace.viewer.sequenceName", "");
        setProp("editWorkspace.viewer.frames", 0);
        setProp("editWorkspace.viewer.duration", "00:00:00:00");
        setProp("editWorkspace.viewer.inOut", "");
        setProp("editWorkspace.viewer.inPos", 0.0);
        setProp("editWorkspace.viewer.outPos", 0.0);
        setProp("editWorkspace.viewer.progress", 0.0);
        setProp("editWorkspace.viewer.scene", "black");
        setProp("editWorkspace.inspector.clipName", "");
        setProp("editWorkspace.inspector.groups", QVariantList());
        setProp("editWorkspace.inspector.effects", QVariantList());
        setProp("editWorkspace.markersList.markers", QVariantList());
        setProp("editWorkspace.timelineIndex.rows", QVariantList());
        return;
    }
    const QJsonObject seq = seqs.first().toObject();
    const double fps = seq.value("fps").toDouble(25), dur = seq.value("duration").toDouble();
    const int w = seq.value("width").toInt(1920), h = seq.value("height").toInt(1080);

    // Timeline: the sequence's tracks with nothing on them yet (clips arrive with the timeline stage).
    // Eight ruler marks on round steps (1, 2, 5, 10, 15, 30 s, 1, 2, 5, 10 min...) covering at least a minute,
    // as Premiere opens an empty sequence.
    const double want = std::max(dur, 60.0) / 8.0;
    double step = 1;
    for (double s : {1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0, 900.0, 1800.0, 3600.0})
        if ((step = s) >= want) break;
    QVariantList ticks;
    for (int i = 0; i < 8; ++i) ticks << timecode(step * i, fps).left(8);
    // The sequence's real tracks and clips (bridge timeline.get), placed as fractions of the ruler's span.
    const double span = step * 8;
    // Ids are 64-bit and travel as strings (the engine's JSON keeps them exact; a JSON number would not).
    const QString request = QString(R"({"id":1,"method":"timeline.get","params":{"sequence":"%1"}})")
                                .arg(seq.value("id").toString());
    const QJsonObject tl = parseObject(qd_bridge_call(m_project, request.toUtf8().constData(), "project.read")).value("result").toObject();
    auto clipsOf = [&](const QJsonObject &track, bool video) {
        QVariantList clips;
        for (const auto &c : track.value("clips").toArray()) {
            const QJsonObject o = c.toObject();
            clips << QVariantMap{{"start", o.value("start").toDouble() / span}, {"length", o.value("duration").toDouble() / span},
                                 {"label", o.value("name").toString()}, {"color", video ? "blue" : "seafoam"},
                                 {"video", video}, {"fx", !o.value("effects").toArray().isEmpty()}, {"selected", false},
                                 {"enabled", true}, {"scene", "black"}};
        }
        return clips;
    };
    QVariantList tracks;
    const QJsonArray vts = tl.value("videoTracks").toArray(), ats = tl.value("audioTracks").toArray();
    for (int i = int(vts.size()); i >= 1; --i)
        tracks << QVariantMap{{"id", QString("V%1").arg(i)}, {"name", vts[i - 1].toObject().value("name").toString()}, {"height", 36},
                              {"clips", clipsOf(vts[i - 1].toObject(), true)},
                              {"targeted", i == 1}, {"patch", i == 1 ? QVariant("V1") : QVariant()}};
    for (int i = 1; i <= int(ats.size()); ++i)
        tracks << QVariantMap{{"id", QString("A%1").arg(i)}, {"name", ats[i - 1].toObject().value("name").toString()}, {"height", 40},
                              {"audio", true}, {"clips", clipsOf(ats[i - 1].toObject(), false)},
                              {"targeted", i == 1}, {"patch", i == 1 ? QVariant("A1") : QVariant()}};
    startPlayback();
    setProp("editWorkspace.timeline.timelines", QVariant(names));
    setProp("editWorkspace.timeline.currentTimeline", 0);
    setProp("editWorkspace.timeline.fps", fps);
    setProp("editWorkspace.timeline.frames", 0);
    setProp("editWorkspace.timeline.playhead", 0.0);
    setProp("editWorkspace.timeline.inPoint", 0.0);
    setProp("editWorkspace.timeline.outPoint", 0.0);
    setProp("editWorkspace.timeline.ticks", ticks);
    setProp("editWorkspace.timeline.renderBar", QVariantList());
    setProp("editWorkspace.timeline.markers", QVariantList());
    setProp("editWorkspace.timeline.tracks", tracks);

    // Monitors: Source has no clip, Program shows the empty sequence (black).
    setProp("editWorkspace.viewer.sourceClip", "");
    setProp("editWorkspace.viewer.sequenceName", names.isEmpty() ? QString() : names.first());
    setProp("editWorkspace.viewer.fps", fps);
    setProp("editWorkspace.viewer.frames", 0);
    setProp("editWorkspace.viewer.duration", timecode(dur, fps));
    setProp("editWorkspace.viewer.inOut", "");
    setProp("editWorkspace.viewer.progress", 0.0);
    setProp("editWorkspace.viewer.inPos", 0.0);
    setProp("editWorkspace.viewer.outPos", 0.0);
    setProp("editWorkspace.viewer.scene", "black");
    setProp("editWorkspace.viewer.aspect", h > 0 ? double(w) / h : 16.0 / 9.0);

    // Effect Controls: nothing selected.
    setProp("editWorkspace.inspector.clipName", "");
    setProp("editWorkspace.inspector.clipMeta", "");
    setProp("editWorkspace.inspector.groups", QVariantList());
    setProp("editWorkspace.inspector.effects", QVariantList());

    setProp("editWorkspace.markersList.timelineName", names.isEmpty() ? QString() : names.first());
    setProp("editWorkspace.markersList.markers", QVariantList());
    setProp("editWorkspace.timelineIndex.timelineName", names.isEmpty() ? QString() : names.first());
    setProp("editWorkspace.timelineIndex.rows", QVariantList());
}

void DraftCoreEngine::addRecent(const QString &path)
{
    QSettings st;
    QStringList list = st.value("recentProjects").toStringList();
    const QString abs = QFileInfo(path).absoluteFilePath();
    list.removeAll(abs);
    list.prepend(abs);
    while (list.size() > kMaxRecent) list.removeLast();
    st.setValue("recentProjects", list);
    // the home screen shows the first picture of the project's media
    if (m_project) {
        const QJsonArray items = parseObject(qd_panel_json(m_project)).value("items").toArray();
        QString thumb;
        for (const auto &iv : items)
            if (iv.toObject().value("hasVideo").toBool()) { thumb = iv.toObject().value("path").toString(); break; }
        st.setValue("recentThumb/" + QString::fromLatin1(abs.toUtf8().toBase64()), thumb);
        const QJsonArray seqs = parseObject(qd_project_info_json(m_project)).value("sequences").toArray();
        double len = 0;
        for (const auto &s : seqs) len = std::max(len, s.toObject().value("duration").toDouble());
        st.setValue("recentLength/" + QString::fromLatin1(abs.toUtf8().toBase64()), len);
    }
    refreshRecent();
}

void DraftCoreEngine::refreshRecent()
{
    if (!m_window) return;
    QSettings st;
    QVariantList recent;
    const QStringList list = st.value("recentProjects").toStringList();
    const QStringList scenes = {"felucca", "drone", "market", "village"};
    for (const QString &p : list) {
        const QFileInfo fi(p);
        if (!fi.exists() || fi.absolutePath().endsWith("/ui-check")) continue;   // build checks' projects
        const QString key = QString::fromLatin1(p.toUtf8().toBase64());
        const QString thumb = st.value("recentThumb/" + key).toString();
        recent << QVariantMap{{"name", fi.completeBaseName()}, {"path", p}, {"when", whenText(fi.lastModified())},
                              {"size", sizeText(fi.size())}, {"type", "FilmDraft Pro Project"},
                              {"scene", scenes[recent.size() % scenes.size()]},
                              {"thumb", thumb.isEmpty() || !QFileInfo::exists(thumb) ? QString() : ThumbnailProvider::urlFor(thumb)},
                              {"len", timecode(st.value("recentLength/" + key).toDouble(), 25)}};
    }
    setProp("homeView.recent", recent);
    // The welcome line uses the person's name: set in Preferences later, the system account name until then.
    QString user = st.value("userName").toString();
    if (user.isEmpty()) user = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
    setProp("homeView.userName", user);
}
