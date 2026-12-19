// FilmDraft Pro <-> Draft Core: the real engine behind the interface.
//
// Receives every command the interface sends (FilmDraftEngine::execute) and runs it on the Draft Core engine
// through its C API only (qassimz/draft.h, the QassimzDraftCore library), then writes the resulting state back
// into the window's properties (README, "State"). Commands it does not handle yet are logged, like LoggingEngine.
//
// Milestone 1: projects (new, open, save, save as, save a copy, close, recent list, unsaved-changes prompts),
// the Project panel (import, bins, labels, clear, thumbnails) and undo / redo.
#pragma once

#include <QHash>
#include <QPointer>
#include <QQuickImageProvider>
#include <QStringList>
#include <QVariantList>

#include <atomic>
#include <thread>

#include "FilmDraftEngine.h"

struct qd_project;
struct qd_playback;
struct qd_audio_output;
class DraftMonitor;
class QQuickWindow;
class QQmlContext;
class QTimer;

// Thumbnails for the interface: image://fdthumb/<percent-encoded file path>[#seconds]. Decoded on Qt's image
// threads (the engine's thumbnail call opens its own decoder, so it never disturbs playback).
class ThumbnailProvider final : public QQuickImageProvider
{
public:
    ThumbnailProvider();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
    static QString urlFor(const QString &path, double seconds = -1);
};

class DraftCoreEngine final : public FilmDraftEngine
{
    Q_OBJECT
    // Main.qml asks this before showing its stand-in import dialog: the engine uses the system file picker.
    Q_PROPERTY(bool nativeImport READ nativeImport CONSTANT)
public:
    explicit DraftCoreEngine(QObject *parent = nullptr);
    ~DraftCoreEngine() override;

    bool nativeImport() const { return true; }

    // The main window: state is written into its properties, and closing it asks about unsaved changes.
    void attachWindow(QQuickWindow *window);

    // Design tokens from the engine (qd_ui_tokens_json) exposed to the interface as `fdTokens`; Theme.qml takes
    // every colour and size from it. Saved as the "theme" setting; "dark" when unset or unknown.
    void applyTheme(QQmlContext *context, const QString &theme);

    Q_INVOKABLE void execute(const QString &id, const QVariantMap &args) override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    // projects
    void newProject(const QVariantMap &args);
    void openProject(const QString &path);
    void openProjectDialog();
    bool save();
    bool saveAs(bool copyOnly = false);
    bool writeTo(const QString &path);
    bool closeProject();            // false when the user cancels
    bool maybeSave();               // unsaved changes: Save / Don't Save / Cancel
    void chooseLocation();

    // playback (docs/PLAYBACK_OUTPUT.md, step B): the open sequence plays in the Program monitor, its sound
    // goes to the default audio device; the viewer's transport and the timeline playhead follow it.
    void startPlayback();           // the project's first sequence, if it has one
    void stopPlayback();            // before the project is freed or the sequence changes
    void playbackCommand(const QString &id, const QVariantMap &args);
    void refreshViewer();           // position, playing, dropped frames -> viewer and timeline
    unsigned long long currentSequence() const;
    double playheadSeconds() const;

    // timeline (the part playback needs): a new sequence, and the selected media placed at the playhead
    void createSequence(const QVariantMap &args);
    void placeSelectedMedia(bool insert);

    // project panel
    void importMedia(QStringList files);
    void newBin();
    void openBin(const QVariantMap &args);
    void clearSelected();
    void setLabel(const QVariantMap &args);
    void undoRedo(bool undo);

    // state -> interface
    void refreshAll();
    void refreshHeader();
    void refreshPanel();
    void refreshEdit();             // timeline, monitors, inspector: the open sequence, empty like Premiere
    void refreshRecent();
    void setProp(const QString &path, const QVariant &value);
    QVariant prop(const QString &path) const;
    void addRecent(const QString &path);
    void changed();                 // after any edit: unsaved, header, panel
    QString lastError() const;
    QString defaultLocation() const;
    void showHome(bool on);

    // crash recovery (qd_recovery_*): unsaved edits are copied crash-safely a moment after each change; a
    // session that ends without saving or discarding them is offered back on the next launch.
    void startRecovery();
    void startSandbox();            // isolated media check (Windows): qd_sandbox_*, started off the UI thread
    void waitForSandbox();          // import: the check must have settled before this process reads the file
    void offerRecovery();
    void snapshotNow();
    void recoveryDone();            // saved, or changes discarded: the copy is no longer needed
    void setRecoveryKey();          // the project's path, or a unique id while it has none

    qd_project *m_project = nullptr;
    QString m_path;                 // where the project is saved; empty = never saved
    bool m_dirty = false;
    QString m_template;             // new-project template, for the first sequence
    QString m_currentBin;           // engine bin id as a string; empty = project root
    QStringList m_shownIds;         // item ids in the order the media panel shows them
    QPointer<QQuickWindow> m_window;
    QQmlContext *m_context = nullptr;
    QTimer *m_autosave = nullptr;   // debounces snapshots after edits
    QString m_recoveryKey;
    bool m_recoveryOn = false;
    std::thread m_sandboxThread;    // starts the isolated worker: its handshake waits for a process to come up
    std::atomic<bool> m_sandboxOn{false};      // the isolated worker is verified and running
    qd_playback *m_playback = nullptr;
    qd_audio_output *m_audio = nullptr;
    unsigned long long m_playbackSeq = 0;
    QPointer<DraftMonitor> m_monitor;
    QTimer *m_viewerTick = nullptr;
};
