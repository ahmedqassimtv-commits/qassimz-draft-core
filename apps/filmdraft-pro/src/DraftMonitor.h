// The Program monitor's picture (docs/PLAYBACK_OUTPUT.md, step B): shows the current frame of a Draft Core
// playback (qd_playback_frame) as a texture, fitted inside the item with its aspect kept. A frame is copied and
// uploaded only when the playback shows a new one; between frames nothing is copied. Later the frame will stay
// on the graphics card (step D); this item keeps the same shape from outside.
#pragma once

#include <QImage>
#include <QQuickItem>
#include <QTimer>

struct qd_playback;

class DraftMonitor final : public QQuickItem
{
    Q_OBJECT
    // The frame index on screen (-1: none). Tests read it to prove frames advance.
    Q_PROPERTY(qint64 shownFrame READ shownFrame NOTIFY shownFrameChanged)
public:
    explicit DraftMonitor(QQuickItem *parent = nullptr);

    // Main thread. nullptr detaches (before the playback is freed).
    void setPlayback(qd_playback *playback);
    qint64 shownFrame() const { return m_shown; }

signals:
    void shownFrameChanged();

protected:
    // Runs while the GUI thread is blocked (Qt Quick's synchronisation step), so m_playback cannot change under it.
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;

private:
    qd_playback *m_playback = nullptr;
    long long m_uploaded = -2;   // frame index in the texture
    qint64 m_shown = -1;
    QImage m_frame;
    QTimer m_tick;
};
